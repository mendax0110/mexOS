#include "ata.h"
#include "arch/i686/arch.h"
#include "../bus/pci.h"
#include "lib/log.h"
#include "lib/string.h"
#include "ui/console.h"

/// @brief ATA I/O port bases \struct ata_drive
struct ata_drive
{
    bool exists;
    uint16_t base_io;
    uint16_t ctrl_io;
    uint8_t drive_select;  // 0 for master, 1 for slave
    uint32_t size;         // Size in sectors
};

static struct ata_drive drives[4];  // Primary master/slave, Secondary master/slave


/**
 * @brief Check if an ATA request is valid for the given drive, LBA, and sector count
 * @param drive The ATA drive structure
 * @param lba The logical block address
 * @param sector_count The number of sectors to read/write
 * @return true if the request is valid, false otherwise
 */
static bool ata_request_is_valid(const struct ata_drive* drive, const uint32_t lba, const uint8_t sector_count)
{
    return drive && drive->exists && sector_count > 0 &&
           lba < drive->size && sector_count <= drive->size - lba &&
           lba < ATA_LBA28_SECTOR_LIMIT &&
           sector_count <= ATA_LBA28_SECTOR_LIMIT - lba;
}

/**
 * @brief Wait for the drive to be ready (not busy)
 * @param base_io Base I/O port
 * @return 0 on success, -1 on timeout
 */
static int ata_wait_bsy(const uint16_t base_io)
{
    uint32_t timeout = ATA_POLL_TIMEOUT;
    while (timeout--)
    {
        const uint8_t status = inb(base_io + ATA_REG_STATUS);
        if (!(status & ATA_SR_BSY))
        {
            return 0;
        }
    }

    log_error_fmt("ATA drive timeout waiting for BSY, status: 0x%x", (uint32_t)inb(base_io + ATA_REG_STATUS));
    return -1;  // Timeout
}

/**
 * @brief Wait for the drive to be ready for data transfer
 * @param base_io Base I/O port
 * @return 0 on success, -1 on error
 */
static int ata_wait_drq(const uint16_t base_io)
{
    uint32_t timeout = ATA_POLL_TIMEOUT;
    while (timeout--)
    {
        const uint8_t status = inb(base_io + ATA_REG_STATUS);
        if (status & ATA_SR_BSY)
        {
            continue;
        }
        if (status & (ATA_SR_ERR | ATA_SR_DF))
        {
            console_write("ata_wait_drq: status=");
            console_write_hex(status);
            console_write(" error=");
            console_write_hex(inb(base_io + ATA_REG_ERROR));
            console_write("\n");
            log_error_fmt("ATA drive error, status: 0x%x", (uint32_t)status);
            return -1;  // Error
        }
        if (status & ATA_SR_DRQ)
        {
            return 0;  // Ready
        }
    }

    log_error_fmt("ATA drive timeout waiting for DRQ, status: 0x%x", (uint32_t)inb(base_io + ATA_REG_STATUS));
    return -1;  // Timeout
}

/**
 * @brief Detect and identify an ATA drive
 * @param base_io Base I/O port
 * @param ctrl_io Control I/O port
 * @param drive_select 0 for master, 1 for slave
 * @return true if drive exists, false otherwise
 */
static uint32_t ata_identify(const uint16_t base_io, const uint16_t ctrl_io, const uint8_t drive_select)
{
    const char* role = drive_select == ATA_MASTER ? "master" : "slave";

    outb(base_io + ATA_REG_DRIVE, 0xA0 | (drive_select << 4));
    for (int i = 0; i < 4; i++)
    {
        (void)inb(ctrl_io);
    }

    outb(base_io + ATA_REG_SECCOUNT, 0);
    outb(base_io + ATA_REG_LBA_LO, 0);
    outb(base_io + ATA_REG_LBA_MID, 0);
    outb(base_io + ATA_REG_LBA_HI, 0);

    outb(base_io + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    uint8_t status = 0;
    uint32_t timeout = ATA_POLL_TIMEOUT;
    do
    {
        status = inb(base_io + ATA_REG_STATUS);
        if (status == 0 || status == 0xFF)
        {
            log_warn_fmt("ATA %s drive not present at I/O 0x%x (status 0x%x)",
                         role, (uint32_t)base_io, (uint32_t)status);
            return 0;
        }
    }
    while ((status & ATA_SR_BSY) && --timeout);

    if (status & ATA_SR_BSY)
    {
        log_warn_fmt("ATA %s drive at I/O 0x%x busy timeout", role, (uint32_t)base_io);
        return 0;
    }

    const uint8_t signature_mid = inb(base_io + ATA_REG_LBA_MID);
    const uint8_t signature_high = inb(base_io + ATA_REG_LBA_HI);
    if (signature_mid != 0 || signature_high != 0)
    {
        log_warn_fmt("ATA %s drive at I/O 0x%x is not ATA (signature 0x%x/0x%x)",
                     role, (uint32_t)base_io, (uint32_t)signature_mid, (uint32_t)signature_high);
        return 0;
    }

    if (status & (ATA_SR_ERR | ATA_SR_DF))
    {
        log_warn_fmt("ATA %s drive IDENTIFY failed at I/O 0x%x (status 0x%x error 0x%x)",
                     role, (uint32_t)base_io, (uint32_t)status,
                     (uint32_t)inb(base_io + ATA_REG_ERROR));
        return 0;
    }

    if (ata_wait_drq(base_io) != 0)
    {
        log_warn_fmt("ATA %s drive at I/O 0x%x error waiting for IDENTIFY data", role, (uint32_t)base_io);
        return 0;
    }

    uint16_t identify_data[256];
    for (int i = 0; i < 256; i++)
    {
        identify_data[i] = inw(base_io + ATA_REG_DATA);
    }

    // Extract drive size (LBA28 sector count)
    const uint32_t size = ((uint32_t)identify_data[61] << 16) | identify_data[60];

    return size;
}

int ata_init(void)
{
    log_info("Initializing ATA driver");

    memset(drives, 0, sizeof(drives));

    const struct pci_device* ide_controller = pci_find_device_by_class(PCI_CLASS_MASS_STORAGE, PCI_SUBCLASS_IDE);
    if (ide_controller)
    {
        const uint16_t command = pci_config_read_word(ide_controller->bus,
                                                       ide_controller->device,
                                                       ide_controller->function,
                                                       PCI_REG_COMMAND);
        if (!(ide_controller->prog_if & 0x05))
        {
            pci_config_write_word(ide_controller->bus, ide_controller->device,
                                  ide_controller->function, PCI_REG_COMMAND,
                                  (uint16_t)(command | 0x0001));
            log_info_fmt("Enabled I/O decoding for IDE controller %d:%d.%d (ProgIF 0x%x)",
                         ide_controller->bus, ide_controller->device,
                         ide_controller->function, ide_controller->prog_if);
        }
        else
        {
            log_warn_fmt("IDE controller %d:%d.%d uses native channel mode (ProgIF 0x%x); "
                         "legacy ATA ports may not address every channel",
                         ide_controller->bus, ide_controller->device,
                         ide_controller->function, ide_controller->prog_if);
        }
    }
    else
    {
        log_warn("No PCI IDE controller found; probing legacy ATA ports");
    }

    drives[0].base_io = ATA_PRIMARY_IO;
    drives[0].ctrl_io = ATA_PRIMARY_CTRL;
    drives[0].drive_select = ATA_MASTER;
    drives[0].size = ata_identify(ATA_PRIMARY_IO, ATA_PRIMARY_CTRL, ATA_MASTER);
    drives[0].exists = drives[0].size > 0;
    if (drives[0].exists)
    {
        log_info_fmt("Primary master detected, size: %u MB", (drives[0].size * ATA_SECTOR_SIZE) / (1024 * 1024));
    }

    drives[1].base_io = ATA_PRIMARY_IO;
    drives[1].ctrl_io = ATA_PRIMARY_CTRL;
    drives[1].drive_select = ATA_SLAVE;
    drives[1].size = ata_identify(ATA_PRIMARY_IO, ATA_PRIMARY_CTRL, ATA_SLAVE);
    drives[1].exists = drives[1].size > 0;
    if (drives[1].exists)
    {
        log_info_fmt("Primary slave detected, size: %u MB", (drives[1].size * ATA_SECTOR_SIZE) / (1024 * 1024));
    }

    drives[2].base_io = ATA_SECONDARY_IO;
    drives[2].ctrl_io = ATA_SECONDARY_CTRL;
    drives[2].drive_select = ATA_MASTER;
    drives[2].size = ata_identify(ATA_SECONDARY_IO, ATA_SECONDARY_CTRL, ATA_MASTER);
    drives[2].exists = drives[2].size > 0;
    if (drives[2].exists)
    {
        log_info_fmt("Secondary master detected, size: %u MB", (drives[2].size * ATA_SECTOR_SIZE) / (1024 * 1024));
    }

    drives[3].base_io = ATA_SECONDARY_IO;
    drives[3].ctrl_io = ATA_SECONDARY_CTRL;
    drives[3].drive_select = ATA_SLAVE;
    drives[3].size = ata_identify(ATA_SECONDARY_IO, ATA_SECONDARY_CTRL, ATA_SLAVE);
    drives[3].exists = drives[3].size > 0;
    if (drives[3].exists)
    {
        log_info_fmt("Secondary slave detected, size: %u MB", (drives[3].size * ATA_SECTOR_SIZE) / (1024 * 1024));
    }

    return 0;
}

int ata_read_sectors(const uint8_t drive, const uint32_t lba, const uint8_t sector_count, void* buffer)
{
    if (drive >= 4 || !drives[drive].exists)
    {
        log_error_fmt("Invalid drive number %d for read", drive);
        return -1;
    }

    if (sector_count == 0)
    {
        log_warn_fmt("Zero sector count for read on drive %d", drive);
        return 0;
    }

    const struct ata_drive* d = &drives[drive];
    if (!ata_request_is_valid(d, lba, sector_count) || !buffer)
    {
        log_error_fmt("Out-of-range ATA read on drive %d (LBA %u, count %u)", drive, lba, sector_count);
        return -1;
    }

    uint16_t* buf = buffer;

    // Wait for drive to be ready
    if (ata_wait_bsy(d->base_io) != 0)
    {
        log_error_fmt("Drive %d not ready for read", drive);
        return -1;
    }

    outb(d->base_io + ATA_REG_DRIVE, 0xE0 | (d->drive_select << 4) | ((lba >> 24) & 0x0F));
    io_wait();
    if (ata_wait_bsy(d->base_io) != 0)
    {
        log_error_fmt("Drive %d not ready after select for read", drive);
        return -1;
    }

    outb(d->base_io + ATA_REG_SECCOUNT, sector_count);
    outb(d->base_io + ATA_REG_LBA_LO, (uint8_t)lba);
    outb(d->base_io + ATA_REG_LBA_MID, (uint8_t)(lba >> 8));
    outb(d->base_io + ATA_REG_LBA_HI, (uint8_t)(lba >> 16));

    outb(d->base_io + ATA_REG_COMMAND, ATA_CMD_READ_PIO);

    for (int i = 0; i < sector_count; i++)
    {
        if (ata_wait_drq(d->base_io) != 0)
        {
            log_error_fmt("Error waiting for data on drive %d", drive);
            return -1;
        }

        for (int j = 0; j < 256; j++)
        {
            buf[i * 256 + j] = inw(d->base_io + ATA_REG_DATA);
        }
    }

    return 0;
}

int ata_write_sectors(const uint8_t drive, const uint32_t lba, const uint8_t sector_count, const void* buffer)
{
    if (drive >= 4 || !drives[drive].exists)
    {
        log_error_fmt("Invalid drive number %d for write", drive);
        return -1;
    }

    if (sector_count == 0)
    {
        log_warn_fmt("Zero sector count for write on drive %d", drive);
        return 0;
    }

    const struct ata_drive* d = &drives[drive];
    if (!ata_request_is_valid(d, lba, sector_count) || !buffer)
    {
        log_error_fmt("Out-of-range ATA write on drive %d (LBA %u, count %u)", drive, lba, sector_count);
        return -1;
    }

    const uint16_t* buf = buffer;

    if (ata_wait_bsy(d->base_io) != 0)
    {
        log_error_fmt("Drive %d not ready for write", drive);
        return -1;
    }

    outb(d->base_io + ATA_REG_DRIVE, 0xE0 | (d->drive_select << 4) | ((lba >> 24) & 0x0F));
    io_wait();
    if (ata_wait_bsy(d->base_io) != 0)
    {
        log_error_fmt("Drive %d not ready after select for write", drive);
        return -1;
    }

    outb(d->base_io + ATA_REG_SECCOUNT, sector_count);
    outb(d->base_io + ATA_REG_LBA_LO, (uint8_t)lba);
    outb(d->base_io + ATA_REG_LBA_MID, (uint8_t)(lba >> 8));
    outb(d->base_io + ATA_REG_LBA_HI, (uint8_t)(lba >> 16));

    outb(d->base_io + ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);

    for (int i = 0; i < sector_count; i++)
    {
        if (ata_wait_drq(d->base_io) != 0)
        {
            log_error_fmt("Error waiting for write ready on drive %d", drive);
            return -1;
        }

        for (int j = 0; j < 256; j++)
        {
            outw(d->base_io + ATA_REG_DATA, buf[i * 256 + j]);
        }
    }

    outb(d->base_io + ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    if (ata_wait_bsy(d->base_io) != 0)
    {
        log_error_fmt("Error waiting for cache flush on drive %d", drive);
        return -1;
    }

    return 0;
}


bool ata_drive_exists(const uint8_t drive)
{
    if (drive >= 4)
    {
        log_warn_fmt("Invalid drive number %d for existence check", drive);
        return false;
    }
    return drives[drive].exists;
}

uint32_t ata_get_drive_size(const uint8_t drive)
{
    if (drive >= 4 || !drives[drive].exists)
    {
        log_warn_fmt("Invalid drive number %d for size query", drive);
        return 0;
    }
    return drives[drive].size;
}

void ata_shutdown(void)
{
    log_info_fmt("Shutting down ATA driver, %d drives detected", drives[0].exists + drives[1].exists + drives[2].exists + drives[3].exists);
    if (drives[0].exists) log_info_fmt("  Primary master: %u MB", (drives[0].size * ATA_SECTOR_SIZE) / (1024 * 1024));
    if (drives[1].exists) log_info_fmt("  Primary slave: %u MB", (drives[1].size * ATA_SECTOR_SIZE) / (1024 * 1024));
    if (drives[2].exists) log_info_fmt("  Secondary master: %u MB", (drives[2].size * ATA_SECTOR_SIZE) / (1024 * 1024));
    if (drives[3].exists) log_info_fmt("  Secondary slave: %u MB", (drives[3].size * ATA_SECTOR_SIZE) / (1024 * 1024));

    for (int i = 0; i < 4; i++)
    {
        drives[i].exists = false;
        drives[i].size = 0;
    }

    memset(drives, 0, sizeof(drives));
    char msg[64];
    snprintf(msg, sizeof(msg), "%s: ATA driver shutdown complete\n", __FUNCTION__);
    console_write(msg);
}
