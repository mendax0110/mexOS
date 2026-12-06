#include "disk_install.h"
#include "drivers/storage/ata.h"
#include "fs/diskfs.h"
#include "lib/log.h"
#include "lib/string.h"
#include "ui/console.h"


/**
 * @brief Check if a given ATA drive exists by reading its IDENTIFY data.
 * @param drive The ATA drive number (0-3)
 * @param first_lba Pointer to store the first LBA of the data partition
 * @param sector_count Pointer to store the number of sectors in the data partition
 * @return true if the drive exists, false otherwise
 */
bool disk_install_find_data_partition(const uint8_t drive, uint32_t* first_lba, uint32_t* sector_count)
{
    if (!first_lba || !sector_count || !ata_drive_exists(drive))
    {
        return false;
    }

    struct mbr_sector mbr;
    if (ata_read_sectors(drive, 0, 1, &mbr) != 0 || mbr.signature != MBR_SIGNATURE)
    {
        return false;
    }

    const uint32_t disk_sectors = ata_get_drive_size(drive);
    for (uint32_t i = 0; i < 4; i++)
    {
        const struct mbr_partition* part = &mbr.partitions[i];
        if (part->type != MEXOS_DATA_PARTITION_TYPE || !part->sector_count ||
            part->first_lba > disk_sectors ||
            part->sector_count > disk_sectors - part->first_lba)
        {
            continue;
        }

        uint8_t superblock[DISKFS_SECTOR_SIZE];
        if (ata_read_sectors(drive, part->first_lba + DISKFS_SUPERBLOCK_SECTOR,
                             1, superblock) != 0)
        {
            continue;
        }
        const struct diskfs_superblock* diskfs_super = (const struct diskfs_superblock*)superblock;
        if (diskfs_super->magic == DISKFS_MAGIC &&
            diskfs_super->version == DISKFS_VERSION)
        {
            *first_lba = part->first_lba;
            *sector_count = part->sector_count;
            return true;
        }
    }
    return false;
}

#ifdef HDD_INSTALLER_BOOTSTRAP

/**
 * @brief Dummy implementation of disk_install_hdd for the installer bootstrap kernel.
 */
int disk_install_hdd(const uint8_t drive)
{
    UNUSED(drive, "not available in installer bootstrap kernel");
    return -1;
}

#else

#define FAT32_RESERVED_SECTORS 32
#define FAT32_SECTORS_PER_FAT_LIMIT 1024
#define FAT32_ROOT_CLUSTER 2
#define INSTALL_IO_CHUNK_SECTORS 8
#define ATA_LBA28_SECTOR_LIMIT 0x10000000U
#define FAT32_GRAPHICS_KERNEL_START_CLUSTER 3

static const char installer_grub_config[] =
    "set timeout=5\n"
    "set default=0\n"
    "menuentry 'mexOS Desktop' {\n"
    "    set gfxpayload=keep\n"
    "    multiboot /MEXOS.ELF desktop\n"
    "    boot\n"
    "}\n"
    "menuentry 'mexOS User Console' {\n"
    "    terminal_output console\n"
    "    set gfxpayload=text\n"
    "    multiboot /MEXOST.ELF console\n"
    "    boot\n"
    "}\n"
    "menuentry 'mexOS Kernel Console' {\n"
    "    terminal_output console\n"
    "    set gfxpayload=text\n"
    "    multiboot /MEXOST.ELF kernel-console console\n"
    "    boot\n"
    "}\n";

extern const uint8_t _binary_installer_boot_img_start[];
extern const uint8_t _binary_installer_boot_img_end[];
extern const uint8_t _binary_installer_core_img_start[];
extern const uint8_t _binary_installer_core_img_end[];
extern const uint8_t _binary_installer_kernel_elf_start[];
extern const uint8_t _binary_installer_kernel_elf_end[];
extern const uint8_t _binary_installer_text_kernel_elf_start[];
extern const uint8_t _binary_installer_text_kernel_elf_end[];

/**
 * @brief Write a 16-bit value in little-endian format to a byte array.
 * @param data Pointer to the byte array (must have at least 2 bytes)
 * @param value The 16-bit value to write
 */
static void write_le16(uint8_t* data, const uint16_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
}

/**
 * @brief Write a 32-bit value in little-endian format to a byte array.
 * @param data Pointer to the byte array (must have at least 4 bytes)
 * @param value The 32-bit value to write
 */
static void write_le32(uint8_t* data, const uint32_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
    data[2] = (uint8_t)(value >> 16);
    data[3] = (uint8_t)(value >> 24);
}

/**
 * @brief Write a large number of sectors to an ATA drive in smaller chunks.
 * @param drive The ATA drive number (0-3)
 * @param lba The starting LBA to write to
 * @param sectors The total number of sectors to write
 * @param data Pointer to the data to write (must be at least sectors * 512 bytes)
 * @return 0 on success, -1 on error
 */
static int ata_write_chunked(const uint8_t drive, const uint32_t lba, const uint32_t sectors, const void* data)
{
    const uint8_t* bytes = data;
    uint32_t completed = 0;
    while (completed < sectors)
    {
        uint32_t remaining = sectors - completed;
        if (remaining > INSTALL_IO_CHUNK_SECTORS)
        {
            remaining = INSTALL_IO_CHUNK_SECTORS;
        }
        const uint8_t count = (uint8_t)remaining;
        if (ata_write_sectors(drive, lba + completed, count, (void*)(bytes + completed * DISKFS_SECTOR_SIZE)) != 0)
        {
            return -1;
        }
        completed += count;
    }
    return 0;
}

/**
 * @brief Calculate the number of sectors needed for the FAT tables based on the total sectors in the partition.
 * @param total_sectors The total number of sectors in the partition
 * @return The number of sectors needed for each FAT table
 */
static uint32_t fat32_calculate_fat_sectors(const uint32_t total_sectors)
{
    const uint32_t sectors_after_reserved = total_sectors - FAT32_RESERVED_SECTORS + 2;
    return (sectors_after_reserved + 129) / 130;
}

/**
 * @brief Write a single sector to a FAT32 partition on an ATA drive.
 * @param drive The ATA drive number (0-3)
 * @param partition_lba The starting LBA of the partition
 * @param relative_lba The relative LBA within the partition to write to
 * @param data Pointer to the 512-byte sector data to write
 * @return 0 on success, -1 on error
 */
static int fat32_write_sector(const uint8_t drive, const uint32_t partition_lba, const uint32_t relative_lba, const void* data)
{
    return ata_write_sectors(drive, partition_lba + relative_lba, 1, (void*)data);
}

/**
 * @brief Copy a file to a FAT32 partition on an ATA drive, writing in chunks.
 * @param drive The ATA drive number (0-3)
 * @param partition_lba The starting LBA of the partition
 * @param data_start The starting LBA of the data area within the partition
 * @param start_cluster The starting cluster number for the file
 * @param source Pointer to the source data to copy
 * @param size The size of the source data in bytes
 * @return 0 on success, -1 on error
 */
static int fat32_copy_file(const uint8_t drive, const uint32_t partition_lba,
                           const uint32_t data_start, const uint32_t start_cluster,
                           const uint8_t* source, const uint32_t size)
{
    const uint32_t clusters = (size + DISKFS_SECTOR_SIZE - 1) / DISKFS_SECTOR_SIZE;
    uint32_t written = 0;
    while (written < clusters)
    {
        uint32_t remaining = clusters - written;
        if (remaining > INSTALL_IO_CHUNK_SECTORS)
        {
            remaining = INSTALL_IO_CHUNK_SECTORS;
        }
        const uint8_t count = (uint8_t)remaining;
        uint8_t data[INSTALL_IO_CHUNK_SECTORS * DISKFS_SECTOR_SIZE];
        memset(data, 0, sizeof(data));
        const uint32_t byte_offset = written * DISKFS_SECTOR_SIZE;
        uint32_t bytes = size - byte_offset;
        if (bytes > (uint32_t)count * DISKFS_SECTOR_SIZE)
        {
            bytes = (uint32_t)count * DISKFS_SECTOR_SIZE;
        }
        memcpy(data, source + byte_offset, bytes);
        if (ata_write_sectors(drive,
                              partition_lba + data_start +
                                  (start_cluster - FAT32_ROOT_CLUSTER) + written,
                              count, data) != 0)
        {
            return -1;
        }
        written += count;
    }

    return 0;
}

/**
 * @brief Format a FAT32 partition and copy the kernel and GRUB config to it.
 * @param drive The ATA drive number (0-3)
 * @param partition_lba The starting LBA of the partition
 * @param partition_sectors The total number of sectors in the partition
 * @return 0 on success, -1 on error
 */
static int fat32_format_and_copy_kernel(const uint8_t drive, const uint32_t partition_lba, const uint32_t partition_sectors)
{
    const uint32_t graphics_kernel_size =
        (uint32_t)(_binary_installer_kernel_elf_end - _binary_installer_kernel_elf_start);
    const uint32_t graphics_kernel_clusters =
        (graphics_kernel_size + DISKFS_SECTOR_SIZE - 1) / DISKFS_SECTOR_SIZE;
    const uint32_t text_kernel_size =
        (uint32_t)(_binary_installer_text_kernel_elf_end - _binary_installer_text_kernel_elf_start);
    const uint32_t text_kernel_clusters =
        (text_kernel_size + DISKFS_SECTOR_SIZE - 1) / DISKFS_SECTOR_SIZE;
    const uint32_t config_size = sizeof(installer_grub_config) - 1;
    const uint32_t config_clusters = (config_size + DISKFS_SECTOR_SIZE - 1) / DISKFS_SECTOR_SIZE;
    const uint32_t text_kernel_start_cluster =
        FAT32_GRAPHICS_KERNEL_START_CLUSTER + graphics_kernel_clusters;
    const uint32_t config_start_cluster = text_kernel_start_cluster + text_kernel_clusters;
    const uint32_t config_last_cluster = config_start_cluster + config_clusters - 1;
    const uint32_t fat_sectors = fat32_calculate_fat_sectors(partition_sectors);
    const uint32_t data_start = FAT32_RESERVED_SECTORS + 2 * fat_sectors;
    const uint32_t cluster_count = partition_sectors - data_start;

    if (!graphics_kernel_size || !text_kernel_size ||
        graphics_kernel_clusters == 0 || text_kernel_clusters == 0 ||
        config_clusters == 0 ||
        graphics_kernel_clusters + text_kernel_clusters + config_clusters + 1 > cluster_count ||
        fat_sectors > FAT32_SECTORS_PER_FAT_LIMIT)
    {
        log_error("HDD installer: kernel does not fit in the FAT32 boot volume");
        return -1;
    }

    uint8_t sector[DISKFS_SECTOR_SIZE];
    memset(sector, 0, sizeof(sector));
    if (ata_write_chunked(drive, partition_lba, FAT32_RESERVED_SECTORS, sector) != 0)
    {
        return -1;
    }

    sector[0] = 0xEB;
    sector[1] = 0x58;
    sector[2] = 0x90;
    memcpy(sector + 3, "MEXOS   ", 8);
    write_le16(sector + 11, 512);
    sector[13] = 1;
    write_le16(sector + 14, FAT32_RESERVED_SECTORS);
    sector[16] = 2;
    write_le16(sector + 17, 0);
    write_le16(sector + 19, 0);
    sector[21] = 0xF8;
    write_le16(sector + 22, 0);
    write_le16(sector + 24, 63);
    write_le16(sector + 26, 255);
    write_le32(sector + 28, partition_lba);
    write_le32(sector + 32, partition_sectors);
    write_le32(sector + 36, fat_sectors);
    write_le16(sector + 40, 0);
    write_le16(sector + 42, 0);
    write_le32(sector + 44, FAT32_ROOT_CLUSTER);
    write_le16(sector + 48, 1);
    write_le16(sector + 50, 6);
    sector[64] = 0x80;
    sector[66] = 0x29;
    write_le32(sector + 67, 0x4D45584FU);
    memcpy(sector + 71, "MEXOS BOOT ", 11);
    memcpy(sector + 82, "FAT32   ", 8);
    write_le16(sector + 510, MBR_SIGNATURE);
    if (fat32_write_sector(drive, partition_lba, 0, sector) != 0 ||
        fat32_write_sector(drive, partition_lba, 6, sector) != 0)
    {
        return -1;
    }

    memset(sector, 0, sizeof(sector));
    write_le32(sector, 0x41615252);
    write_le32(sector + 484, 0x61417272);
    write_le32(sector + 488,
               cluster_count - graphics_kernel_clusters - text_kernel_clusters -
                   config_clusters - 1);
    write_le32(sector + 492, config_last_cluster + 1);
    write_le32(sector + 508, 0xAA550000);
    if (fat32_write_sector(drive, partition_lba, 1, sector) != 0 ||
        fat32_write_sector(drive, partition_lba, 7, sector) != 0)
    {
        return -1;
    }

    for (uint32_t fat_copy = 0; fat_copy < 2; fat_copy++)
    {
        for (uint32_t batch_start = 0; batch_start < fat_sectors;
             batch_start += INSTALL_IO_CHUNK_SECTORS)
        {
            uint8_t batch[INSTALL_IO_CHUNK_SECTORS * DISKFS_SECTOR_SIZE];
            memset(batch, 0, sizeof(batch));
            uint32_t remaining = fat_sectors - batch_start;
            if (remaining > INSTALL_IO_CHUNK_SECTORS)
            {
                remaining = INSTALL_IO_CHUNK_SECTORS;
            }
            const uint8_t batch_count = (uint8_t)remaining;

            for (uint32_t sector_offset = 0; sector_offset < batch_count; sector_offset++)
            {
                const uint32_t fat_sector = batch_start + sector_offset;
                uint8_t* fat_sector_data = batch + sector_offset * DISKFS_SECTOR_SIZE;
                for (uint32_t entry = 0; entry < 128; entry++)
                {
                    const uint32_t cluster = fat_sector * 128 + entry;
                    uint32_t value = 0;
                    if (cluster == 0)
                    {
                    	value = 0x0FFFFFF8;
                    }
                    else if (cluster == 1)
                    {
                    	value = 0x0FFFFFFF;
                    }
                    else if (cluster == FAT32_ROOT_CLUSTER)
                    {
                    	value = 0x0FFFFFFF;
                    }
                    else if (cluster >= FAT32_GRAPHICS_KERNEL_START_CLUSTER &&
                             cluster < FAT32_GRAPHICS_KERNEL_START_CLUSTER +
                                           graphics_kernel_clusters - 1)
                    {
                        value = cluster + 1;
                    }
                    else if (cluster == FAT32_GRAPHICS_KERNEL_START_CLUSTER +
                                           graphics_kernel_clusters - 1)
                    {
                        value = 0x0FFFFFFF;
                    }
                    else if (cluster >= text_kernel_start_cluster &&
                             cluster < text_kernel_start_cluster + text_kernel_clusters - 1)
                    {
                        value = cluster + 1;
                    }
                    else if (cluster == text_kernel_start_cluster + text_kernel_clusters - 1)
                    {
                        value = 0x0FFFFFFF;
                    }
                    else if (cluster >= config_start_cluster && cluster < config_last_cluster)
                    {
                        value = cluster + 1;
                    }
                    else if (cluster == config_last_cluster)
                    {
                        value = 0x0FFFFFFF;
                    }
                    write_le32(fat_sector_data + entry * 4, value);
                }
            }

            const uint32_t lba = FAT32_RESERVED_SECTORS + fat_copy * fat_sectors + batch_start;
            if (ata_write_chunked(drive, partition_lba + lba, batch_count, batch) != 0)
            {
                return -1;
            }
        }
    }

    memset(sector, 0, sizeof(sector));
    memcpy(sector, "MEXOS BOOT ", 11);
    sector[11] = 0x08;
    uint8_t* kernel_entry = sector + 32;
    memcpy(kernel_entry, "MEXOS   ELF", 11);
    kernel_entry[11] = 0x20;
    write_le16(kernel_entry + 20, 0);
    write_le16(kernel_entry + 26, FAT32_GRAPHICS_KERNEL_START_CLUSTER);
    write_le32(kernel_entry + 28, graphics_kernel_size);
    uint8_t* text_kernel_entry = sector + 64;
    memcpy(text_kernel_entry, "MEXOST  ELF", 11);
    text_kernel_entry[11] = 0x20;
    write_le16(text_kernel_entry + 20, (uint16_t)(text_kernel_start_cluster >> 16));
    write_le16(text_kernel_entry + 26, (uint16_t)text_kernel_start_cluster);
    write_le32(text_kernel_entry + 28, text_kernel_size);
    uint8_t* config_entry = sector + 96;
    memcpy(config_entry, "GRUB    CFG", 11);
    config_entry[11] = 0x20;
    write_le16(config_entry + 20, (uint16_t)(config_start_cluster >> 16));
    write_le16(config_entry + 26, (uint16_t)config_start_cluster);
    write_le32(config_entry + 28, config_size);
    if (fat32_write_sector(drive, partition_lba, data_start, sector) != 0)
    {
        return -1;
    }

    if (fat32_copy_file(drive, partition_lba, data_start,
                        FAT32_GRAPHICS_KERNEL_START_CLUSTER,
                        _binary_installer_kernel_elf_start, graphics_kernel_size) != 0 ||
        fat32_copy_file(drive, partition_lba, data_start, text_kernel_start_cluster,
                        _binary_installer_text_kernel_elf_start, text_kernel_size) != 0 ||
        fat32_copy_file(drive, partition_lba, data_start, config_start_cluster,
                        (const uint8_t*)installer_grub_config, config_size) != 0)
    {
        return -1;
    }

    return 0;
}

int disk_install_hdd_mexfs_only(const uint8_t drive)
{
	const uint32_t disk_sectors = ata_get_drive_size(drive);
	const uint32_t minimum_data_sectors = DISKFS_DATA_START + DISKFS_MAX_BLOCKS;

	if (!ata_drive_exists(drive) ||
		disk_sectors == 0 ||
		disk_sectors > ATA_LBA28_SECTOR_LIMIT ||
		disk_sectors <= MEXFS_ONLY_PARTITION_LBA ||
		disk_sectors - MEXFS_ONLY_PARTITION_LBA < minimum_data_sectors)
	{
		log_error_fmt("HDD installer: drive %d is too small for mexFS-only installation", drive);
		return -1;
	}

	const uint32_t data_sectors = disk_sectors - MEXFS_ONLY_PARTITION_LBA;
	console_write("Installing mexFS-only data partition...\n");
	console_write("Formatting the mexFS data partition...\n");

	if (diskfs_format_partition(drive, MEXFS_ONLY_PARTITION_LBA, data_sectors) != 0)
	{
		log_error("HDD installer: failed to format the mexFS data partition");
		return -1;
	}

	console_write("Writing the partition table...\n");
	struct mbr_sector mbr;
	memset(&mbr, 0, sizeof(mbr));

	mbr.partitions[0].type = MEXOS_DATA_PARTITION_TYPE;
	mbr.partitions[0].first_lba = MEXFS_ONLY_PARTITION_LBA;
	mbr.partitions[0].sector_count = data_sectors;
	mbr.signature = MBR_SIGNATURE;

	if (ata_write_sectors(drive, 0, 1, &mbr) != 0)
	{
		log_error("HDD installer: failed to write the partition table");
		return -1;
	}

	if (!disk_install_find_data_partition(drive, &(uint32_t){0}, &(uint32_t){0}))
	{
		log_error("HDD installer: failed to verify the mexFS data partition");
		return -1;
	}

	log_info_fmt("Installed mexFS-only data partition on ATA drive %d (partition LBA %u, data %u sectors)", drive, MEXFS_ONLY_PARTITION_LBA, data_sectors);
	return 0;
}

int disk_install_hdd(const uint8_t drive)
{
    const uint32_t disk_sectors = ata_get_drive_size(drive);
    const uint32_t data_start = MEXOS_BOOT_PARTITION_LBA + MEXOS_BOOT_PARTITION_SECTORS;
    const uint32_t boot_size = (uint32_t)(_binary_installer_boot_img_end - _binary_installer_boot_img_start);
    const uint32_t core_size = (uint32_t)(_binary_installer_core_img_end - _binary_installer_core_img_start);
    const uint32_t core_sectors = core_size / DISKFS_SECTOR_SIZE;
    const uint32_t minimum_data_sectors = DISKFS_DATA_START + DISKFS_MAX_BLOCKS;

	if (!ata_drive_exists(drive) || disk_sectors > ATA_LBA28_SECTOR_LIMIT ||
        disk_sectors <= data_start || disk_sectors - data_start < minimum_data_sectors ||
        boot_size != DISKFS_SECTOR_SIZE || core_size == 0 ||
        core_sectors >= MEXOS_BOOT_PARTITION_LBA)
    {
        log_error_fmt("HDD installer: drive %d is too small or installer payload is invalid", drive);
        return -1;
    }

    const uint32_t data_sectors = disk_sectors - data_start;
    console_write("Creating FAT32 boot volume and copying the kernel...\n");
    if (fat32_format_and_copy_kernel(drive, MEXOS_BOOT_PARTITION_LBA, MEXOS_BOOT_PARTITION_SECTORS) != 0)
    {
        log_error("HDD installer: failed to create the FAT32 boot volume");
        return -1;
    }

    console_write("Writing the GRUB BIOS bootloader...\n");
    if (ata_write_chunked(drive, 1, core_sectors, _binary_installer_core_img_start) != 0)
    {
        log_error("HDD installer: failed to write GRUB core image");
        return -1;
    }

    console_write("Writing the partition table...\n");
    struct mbr_sector mbr;
    memset(&mbr, 0, sizeof(mbr));
    memcpy(mbr.boot_code, _binary_installer_boot_img_start, sizeof(mbr.boot_code));
    mbr.partitions[0].status = 0x80;
    mbr.partitions[0].type = 0x0C;
    mbr.partitions[0].first_lba = MEXOS_BOOT_PARTITION_LBA;
    mbr.partitions[0].sector_count = MEXOS_BOOT_PARTITION_SECTORS;
    mbr.partitions[1].type = MEXOS_DATA_PARTITION_TYPE;
    mbr.partitions[1].first_lba = data_start;
    mbr.partitions[1].sector_count = data_sectors;
    mbr.signature = MBR_SIGNATURE;
    if (ata_write_sectors(drive, 0, 1, &mbr) != 0)
    {
        log_error("HDD installer: failed to write the partition table");
        return -1;
    }

    console_write("Formatting the mexFS data partition...\n");
    if (diskfs_format_partition(drive, data_start, data_sectors) != 0)
    {
        log_error("HDD installer: failed to create the mexFS data volume");
        return -1;
    }

    log_info_fmt("Installed BIOS GRUB on ATA drive %d (boot %u sectors, data %u sectors)", drive, MEXOS_BOOT_PARTITION_SECTORS, data_sectors);
    return 0;
}

#endif
