#ifndef KERNEL_DISK_INSTALL_H
#define KERNEL_DISK_INSTALL_H

#include "../../shared/types.h"

/**
 * @brief Constants for disk installation
 */
#define MEXOS_BOOT_PARTITION_LBA 4096U
#define MEXOS_BOOT_PARTITION_SECTORS 131072U
#define MEXOS_DATA_PARTITION_TYPE 0x83

/**
 * @brief Constants for FAT32 formatting
 */
#define MBR_SIGNATURE 0xAA55
#define MBR_PARTITION_TABLE_OFFSET 446

/**
 * @brief LBA of the only partition for mexFS-only installation
 */
#define MEXFS_ONLY_PARTITION_LBA 2048U

/**
 * @brief MBR partition entry structure \struct mbr_partition
 */
struct mbr_partition
{
	uint8_t status;
	uint8_t first_chs[3];
	uint8_t type;
	uint8_t last_chs[3];
	uint32_t first_lba;
	uint32_t sector_count;
} PACKED;

/**
 * @brief MBR sector structure \struct mbr_sector
 */
struct mbr_sector
{
	uint8_t boot_code[MBR_PARTITION_TABLE_OFFSET];
	struct mbr_partition partitions[4];
	uint16_t signature;
} PACKED;

/**
 * @brief Find the data partition on a given ATA drive.
 * @param drive The ATA drive number (0-3)
 * @param first_lba Pointer to store the first LBA of the data partition
 * @param sector_count Pointer to store the number of sectors in the data partition
 * @return true if the data partition is found, false otherwise
 */
bool disk_install_find_data_partition(uint8_t drive, uint32_t* first_lba, uint32_t* sector_count);

/**
 * @brief Install mexOS on a given ATA drive.
 * @param drive The ATA drive number (0-3)
 * @return 0 on success, -1 on error
 */
int disk_install_hdd(uint8_t drive);

/**
 * @brief Install only the mexFS data partition on a given ATA drive, without creating a boot partition.
 * @param drive The ATA drive number (0-3)
 * @return A non-negative value on success, or -1 on error
 */
int disk_install_hdd_mexfs_only(uint8_t drive);

#endif
