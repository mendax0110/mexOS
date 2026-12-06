#ifndef KERNEL_DISK_INSTALLER_H
#define KERNEL_DISK_INSTALLER_H

#include "../../shared/types.h"

/**
 * @brief Show interactive installer dialog for disk selection
 * @return Selected drive number (0-3), or -1 if user cancels/no disks
 */
int disk_installer_dialog(void);

/**
 * @brief Show interactive installer dialog for disk installation
 * @return Selected drive number (0-3), or -1 if user cancels/no disks
 */
int disk_installer_install_dialog(void);

#endif // KERNEL_DISK_INSTALLER_H
