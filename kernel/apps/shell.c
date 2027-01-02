#include "shell.h"
#include "ui/console.h"
#include "drivers/input/keyboard.h"
#include "fs/fs.h"
#include "fs/diskfs.h"
#include "apps/disk_installer.h"
#include "apps/disk_install.h"
#include "lib/log.h"
#include "exec/elf.h"
#include "core/initrd.h"
#include "ui/vterm.h"
#include "lib/string.h"
#include "sched/sched.h"
#include "mm/pmm.h"
#include "mm/heap.h"
#include "arch/i686/arch.h"
#include "sched/timer.h"
#include "sysmon/sysmon.h"
#include "lib/debug_utils.h"
#include "ui/basic.h"
#include "ui/tui.h"
#include "editor.h"
#include "../../tests/test_runner.h"
#include "include/addr.h"
#include "drivers/char/rtc.h"
#include "drivers/bus/acpi.h"
#include "drivers/bus/pci.h"
#include "drivers/storage/ahci.h"
#include "drivers/storage/ata.h"
#include "drivers/video/vesa.h"
#include "drivers/network/network.h"
#include "drivers/network/yukon2.h"
#include "drivers/usb/usb_controller.h"
#include "perm/perm.h"

#define CMD_BUFFER_SIZE 256
#define MAX_ARGS 16
#define HISTORY_SIZE 32

static char cmd_buffer[CMD_BUFFER_SIZE];
static uint32_t cmd_pos = 0;

static char history[HISTORY_SIZE][CMD_BUFFER_SIZE];
static uint32_t history_count = 0;
static int32_t history_pos = 0;
static char temp_buffer[CMD_BUFFER_SIZE];

static void* memtest_ptrs[64];

static void shell_prompt(void)
{
    const kernel_user_id* user = get_current_user();
	const char* username = (user && user->username) ? user->username : "guest";

	console_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    console_write(username);
    console_write("@mexOS:");

    console_set_color(VGA_LIGHT_GREY, VGA_BLACK);
    console_write(fs_get_cwd());
    console_write("$ ");
}

static void history_add(const char* cmd)
{
    if (cmd[0] == '\0')
    {
        return;
    }

    if (history_count > 0
        && strcmp(history[(history_count - 1) % HISTORY_SIZE], cmd) == 0)
    {
        return;
    }

    const uint32_t idx = history_count % HISTORY_SIZE;
    strncpy(history[idx], cmd, CMD_BUFFER_SIZE - 1);
    history[idx][CMD_BUFFER_SIZE - 1] = '\0';
    history_count++;
}

static void clear_line(void)
{
    while (cmd_pos > 0)
    {
        console_putchar('\b');
        console_putchar(' ');
        console_putchar('\b');
        cmd_pos--;
    }
}

static void display_buffer(void)
{
    for (uint32_t i = 0; i < cmd_pos; i++)
    {
        console_putchar(cmd_buffer[i]);
    }
}

static int parse_args(char* cmd, char* argv[])
{
    int argc = 0;
    char* p = cmd;

    while (*p && argc < MAX_ARGS)
    {
        while (*p == ' ')
        {
            p++;
        }
        if (*p == '\0')
        {
            break;
        }
        argv[argc++] = p;
        while (*p && *p != ' ')
        {
            p++;
        }
        if (*p)
        {
            *p++ = '\0';
        }
    }
    return argc;
}

static bool shell_command_contains_slash(const char* command)
{
    while (command && *command)
    {
        if (*command == '/')
        {
            return true;
        }
        command++;
    }

    return false;
}

static bool shell_copy_path(char* dest, const char* src)
{
    if (!dest || !src)
    {
        return false;
    }

    strncpy(dest, src, FS_MAX_PATH - 1);
    dest[FS_MAX_PATH - 1] = '\0';
    return true;
}

static bool shell_resolve_program_path(const char* command, char* resolved_path)
{
    if (!command || !resolved_path || command[0] == '\0')
    {
        return false;
    }

    if (shell_command_contains_slash(command))
    {
        return fs_exists(command) && !fs_is_dir(command) && shell_copy_path(resolved_path, command);
    }

    if (fs_exists(command) && !fs_is_dir(command))
    {
        return shell_copy_path(resolved_path, command);
    }

    char bin_path[FS_MAX_PATH];
    snprintf(bin_path, sizeof(bin_path), "/bin/%s", command);
    if (fs_exists(bin_path) && !fs_is_dir(bin_path))
    {
        return shell_copy_path(resolved_path, bin_path);
    }

    return false;
}

static uint8_t shell_get_current_terminal_id(void)
{
    const struct task* current = sched_get_current();
    const int term_id = current ? vterm_get_by_pid(current->pid) : -1;
    return (term_id >= 0 && term_id < VTERM_MAX_COUNT) ? (uint8_t)term_id : vterm_get_active_id();
}

static bool shell_spawn_user_program(const char* path, const int argc, char* argv[],
                                     const uint8_t terminal_id, const bool wait_for_exit,
                                     struct task** out_task)
{
    if (!path)
    {
        return false;
    }

    const struct task* current = sched_get_current();
    const uint8_t restore_terminal_id = shell_get_current_terminal_id();

    const char* exec_argv[MAX_ARGS + 1];
    int exec_argc = argc;
    if (exec_argc <= 0)
    {
        exec_argv[0] = path;
        exec_argv[1] = NULL;
        exec_argc = 1;
    }
    else
    {
        for (int i = 0; i < exec_argc && i < MAX_ARGS; i++)
        {
            exec_argv[i] = argv[i];
        }
        exec_argv[exec_argc] = NULL;
    }

    struct task* task = task_create_user(0, TASK_PRIORITY_NORMAL);
    if (!task)
    {
        console_write("Error: Failed to create user task\n");
        return false;
    }

    task->state = TASK_BLOCKED;

    page_directory_t* task_pd = PTR_FROM_U32_TYPED(page_directory_t, task->context.cr3);
    struct elf_load_result result;
    uint32_t user_stack_base = 0;
    uint32_t user_stack_top = 0;

    if (elf_load_program(path, task_pd, exec_argc, exec_argv, &result, &user_stack_base, &user_stack_top) != 0)
    {
        console_write("Error: Failed to load ");
        console_write(path);
        console_write("\n");
        task_destroy(task->id);
        return false;
    }

    task->user_entry = result.entry_point;
    task->user_stack = user_stack_base;
    task->user_stack_top = user_stack_top;

    if (terminal_id < VTERM_MAX_COUNT)
    {
        vterm_set_owner(terminal_id, task->pid);
    }

    task->state = TASK_READY;

    if (wait_for_exit)
    {
        int32_t status = 0;
        const pid_t waited = task_wait(task->pid, &status);
        if (current && restore_terminal_id < VTERM_MAX_COUNT)
        {
            vterm_set_owner(restore_terminal_id, current->pid);
        }
        return waited >= 0;
    }

    if (out_task)
    {
        *out_task = task;
    }

    return true;
}

static bool shell_try_run_user_command(const int argc, char* argv[])
{
    char path[FS_MAX_PATH];
    if (!shell_resolve_program_path(argv[0], path))
    {
        return false;
    }

    return shell_spawn_user_program(path, argc, argv, shell_get_current_terminal_id(), true, NULL);
}

static void cmd_help(void)
{
    console_write("Available commands:\n");
    console_write("  help    - Show this help message\n");
    console_write("  clear   - Clear the screen\n");
    console_write("  ps      - List running tasks\n");
    console_write("  kill    - Terminate a task by PID\n");
    console_write("  mem     - Show memory usage\n");
    console_write("  defrag  - Defragment kernel heap\n");
    console_write("  echo    - Echo arguments\n");
    console_write("  uptime  - Show system uptime\n");
    console_write("  ls      - List directory contents\n");
    console_write("  cd      - Change directory\n");
    console_write("  pwd     - Print working directory\n");
    console_write("  cat     - Display file contents\n");
    console_write("  sh      - Start the user-space shell\n");
    console_write("  mkdir   - Create a new directory\n");
    console_write("  rm      - Remove a file or directory\n");
    console_write("  rmdir   - Remove an empty directory\n");
    console_write("  touch   - Create an empty file\n");
    console_write("  edit    - Edit a file\n");
    console_write("  write   - Write text to file\n");
    console_write("  log     - Show system log\n");
    console_write("  clcache - Clear filesystem cache\n");
    console_write("  sync    - Sync filesystem to disk\n");
    console_write("  diskinfo- Show disk filesystem status\n");
    console_write("  disksetup-Erase and install mexOS on an IDE drive\n");
    console_write("  shutdown- Shutdown the system\n");
    console_write("  reboot  - Reboot the system\n");
    console_write("  cpu     - Show CPU Task usage\n");
    console_write("  sysmon  - Show system statistics\n");
    console_write("  trace   - Show function trace\n");
    console_write("  clrtrace- Clear trace buffer\n");
    console_write("  memdump - Dump memory region\n");
    console_write("  registers- Dump CPU registers\n");
    console_write("  basic   - Enter BASIC interpreter\n");
    console_write("  spawn   - Spawn a user program on terminal 1\n");
    console_write("  forktest- Test fork() syscall\n");
    console_write("  tty     - Show current terminal info\n");
    console_write("  tty N   - Switch to terminal N (0-3)\n");
    console_write("  test    - Run unit tests\n");
    console_write("  dash    - Show System Dashboard\n");
    console_write("  panic   - Trigger kernel panic\n");
    console_write("  memtest  - Run memory allocation test\n");
    console_write("  memfree - Run memory free test\n");
    console_write("  logcl - Clear system log\n");
    console_write("  logstats - Get log statistics\n");
    console_write("  login - Login as user/root\n");
    console_write("  logout - Logout current user\n");
    console_write("  whoami - checks which user is logged in\n");
    console_write("  usbinfo - Show USB controller and port status\n");
	console_write("  usb - Interact with USB's\n");
    console_write("  net     - Show network status/diagnostics\n");
    console_write("User-space programs in /bin can also be run directly.\n");
    console_write("Shortcuts:\n");
    console_write("  Ctrl+F1-F4    - Switch terminals\n");
    console_write("  PageUp/Down   - Scroll terminal history\n");
    console_write("  Alt+Home/End  - Scroll to top/bottom\n");
}

static void cmd_clear(void)
{
    console_clear();
}

static void cmd_ps(void)
{
    console_write("PID  STATE    PRIORITY\n");
    console_write("----------------------\n");

    const struct task* t = sched_get_task_list();
    while (t)
    {
        console_write("  ");
        console_write_dec(t->pid);
        console_write("  ");
        console_write(task_state_to_string(t->state));
        console_write("  ");
        console_write(task_priority_to_string(t->priority));
        console_write("\n");

        t = t->next;
    }
}

static void cmd_kill(const uint8_t pid)
{
    const struct task* t = sched_get_task_list();
    while (t)
    {
        if (t->pid == pid)
        {
            task_destroy(t->id);
            console_write("Task ");
            console_write_dec(pid);
            console_write(" terminated.\n");
            return;
        }
        t = t->next;
    }
    console_write("No such task with PID ");
    console_write_dec(pid);
    console_write(".\n");
}

static void cmd_mem(void)
{
    console_write("Physical Memory:\n");
    console_write("  Total blocks: ");
    console_write_dec(pmm_get_block_count());
    console_write("\n  Used blocks:  ");
    console_write_dec(pmm_get_used_block_count());
    console_write("\n  Free blocks:  ");
    console_write_dec(pmm_get_free_block_count());
    console_write("\n  Free memory:  ");
    console_write_dec(pmm_get_free_block_count() * 4);
    console_write(" KB\n");

    uint32_t free_blocks = 0;
    uint32_t largest_free = 0;
    heap_get_fragmentation(&free_blocks, &largest_free);

    console_write("Kernel Heap:\n");
    console_write("  Total: ");
    console_write_dec(heap_get_used() + heap_get_free());
    console_write(" bytes\n  Used:  ");
    console_write_dec(heap_get_used());
    console_write(" bytes\n  Free: ");
    console_write_dec(heap_get_free());
    console_write(" bytes\n  Free blocks: ");
    console_write_dec(free_blocks);
    console_write("\n  Largest free block: ");
    console_write_dec(largest_free);
    console_write(" bytes\n");
}

static void cmd_defrag(void)
{
    uint32_t free_before, largest_before;
    heap_get_fragmentation(&free_before, &largest_before);

    heap_defragment();

    uint32_t free_after, largest_after;
    heap_get_fragmentation(&free_after, &largest_after);

    console_write("Heap defragmentation completed.\n");
    console_write("Free blocks: ");
    console_write_dec(free_before);
    console_write(" -> ");
    console_write_dec(free_after);
    console_write("\nLargest free block: ");
    console_write_dec(largest_before);
    console_write(" -> ");
    console_write_dec(largest_after);
    console_write(" bytes\n");
}

static void cmd_echo(const int argc, char* argv[])
{
    for (int i = 1; i < argc; i++)
    {
        console_write(argv[i]);
        if (i < argc - 1)
        {
            console_putchar(' ');
        }
    }
    console_putchar('\n');
}

static void cmd_uptime(void)
{
    const uint32_t seconds = timer_get_seconds();
    const uint32_t minutes = timer_get_minutes();
    const uint32_t hours = timer_get_hours();

    console_write("Uptime: ");
    console_write_dec(hours);
    console_write("h ");
    console_write_dec(minutes % 60);
    console_write("m ");
    console_write_dec(seconds % 60);
    console_write("s\n");
}

static void cmd_version(void)
{
    console_write("mexOS Microkernel v0.1\n");
    console_write("Architecture: i686\n");
}

static void cmd_ls(const int argc, char* argv[])
{
    const char* path = (argc > 1) ? argv[1] : ".";
    char buffer[1024];

    const int ret = fs_list_dir(path, buffer, sizeof(buffer));
    if (ret == FS_ERR_NOT_FOUND)
    {
        console_write("ls: directory not found\n");
        return;
    }
    if (ret == FS_ERR_NOT_DIR)
    {
        console_write("ls: not a directory\n");
        return;
    }
    if (ret == 0)
    {
        console_write("(empty)\n");
        return;
    }

    console_write(buffer);
}

static void cmd_cd(const int argc, char* argv[])
{
    const char* path = (argc > 1) ? argv[1] : "/";

    const int ret = fs_change_dir(path);
    if (ret == FS_ERR_NOT_FOUND)
    {
        console_write("cd: directory not found\n");
        return;
    }
    if (ret == FS_ERR_NOT_DIR)
    {
        console_write("cd: not a directory\n");
        return;
    }
}

static void cmd_pwd(void)
{
    console_write(fs_get_cwd());
    console_write("\n");
}

static void cmd_cat(const int argc, char* argv[])
{
    if (argc < 2)
    {
        console_write("cat: missing file operand\n");
        return;
    }

    char buffer[FS_MAX_FILE_SIZE + 1];

    const int ret = fs_read(argv[1], buffer, FS_MAX_FILE_SIZE);

    if (ret == FS_ERR_NOT_FOUND)
    {
        console_write("cat: file not found\n");
        return;
    }
    if (ret == FS_ERR_IS_DIR)
    {
        console_write("cat: is a directory\n");
        return;
    }
    if (ret == 0)
    {
        return;
    }

    buffer[ret] = '\0';
    console_write(buffer);
    if (ret > 0 && buffer[ret - 1] != '\n')
    {
        console_write("\n");
    }
}

static void cmd_mkdir(const int argc, char* argv[])
{
    if (argc < 2)
    {
        console_write("mkdir: missing directory name\n");
        return;
    }

    const int ret = fs_create_dir(argv[1]);
    if (ret == FS_ERR_EXISTS)
    {
        console_write("mkdir: directory already exists\n");
        return;
    }
    if (ret == FS_ERR_FULL)
    {
        console_write("mkdir: filesystem full\n");
        return;
    }
    if (ret == FS_ERR_NOT_FOUND)
    {
        console_write("mkdir: parent directory not found\n");
        return;
    }
}

static void cmd_rm(const int argc, char* argv[])
{
    if (argc < 2)
    {
        console_write("rm: missing operand\n");
        return;
    }

    const int ret = fs_remove(argv[1]);
    if (ret == FS_ERR_NOT_FOUND)
    {
        console_write("rm: file or directory not found\n");
        return;
    }
    if (ret == FS_ERR_NOT_EMPTY)
    {
        console_write("rm: directory not empty\n");
        return;
    }
    if (ret == FS_ERR_INVALID)
    {
        console_write("rm: cannot remove root directory\n");
        return;
    }
}

static void cmd_rmdir(const int argc, char* argv[])
{
    if (argc < 2)
    {
        console_write("rmdir: missing directory name\n");
        return;
    }

    const int ret = fs_remove(argv[1]);
    if (ret == FS_ERR_NOT_FOUND)
    {
        console_write("rmdir: directory not found\n");
        return;
    }
    if (ret == FS_ERR_NOT_EMPTY)
    {
        console_write("rmdir: directory not empty\n");
        return;
    }
    if (ret == FS_ERR_INVALID)
    {
        console_write("rmdir: cannot remove root directory\n");
        return;
    }
}

static void cmd_touch(const int argc, char* argv[])
{
    if (argc < 2)
    {
        console_write("touch: missing file operand\n");
        return;
    }

    if (fs_exists(argv[1]))
    {
        return;
    }

    const int ret = fs_create_file(argv[1]);
    if (ret == FS_ERR_FULL)
    {
        console_write("touch: filesystem full\n");
        return;
    }
    if (ret == FS_ERR_NOT_FOUND)
    {
        console_write("touch: parent directory not found\n");
        return;
    }
}

static void cmd_clear_cache(void)
{
    fs_clear_cache();
    log_info("Filesystem cache cleared");
    console_write("Filesystem cache cleared\n");
}

static void cmd_log(void)
{
    log_dump();
}

static void cmd_sync(void)
{
    if (fs_is_disk_enabled())
    {
        fs_sync();
        log_info("Filesystem synced to disk");
        console_write("Filesystem synced to disk\n");
    }
    else
    {
        console_write("Disk filesystem not enabled\n");
    }
}

static void cmd_diskinfo(void)
{
    if (fs_is_disk_enabled())
    {
        console_write("Persistent disk filesystem: ENABLED\n");
        console_write("Files are saved to disk automatically\n");
    }
    else
    {
        console_write("Persistent disk filesystem: DISABLED\n");
        console_write("Files are stored in RAM only (lost on reboot)\n");
    }
}

static void cmd_disksetup(void)
{
    const int selected_drive = disk_installer_install_dialog();
    if (selected_drive < 0)
    {
        console_write("\nDisk installation cancelled.\n");
        return;
    }

    if (fs_is_disk_enabled())
    {
        if (fs_sync() != 0 || diskfs_unmount() != 0)
        {
            console_write("Could not sync/unmount the current disk filesystem; refusing to erase.\n");
            return;
        }
    }

    console_write("\nInstalling mexOS; this can take several minutes...\n");
    const uint8_t drive = (uint8_t)selected_drive;
#if CONFIG_BOOT_QEMU_MEXFS_ONLY && !defined(HDD_INSTALLER_BOOTSTRAP)
	const int install_result = disk_install_hdd_mexfs_only(drive);
#else
	const int install_result = disk_install_hdd(drive);
#endif

	if (install_result != 0)
    {
        console_write("Installation failed. Do not reboot until the disk has been checked.\n");
        return;
    }

    uint32_t first_lba = 0;
    uint32_t sector_count = 0;
    if (!disk_install_find_data_partition(drive, &first_lba, &sector_count) ||
        fs_enable_disk_partition(drive, first_lba, sector_count) != 0)
    {
        console_write("Installed, but could not mount the mexFS data partition.\n");
        return;
    }

    log_load("/var/log/kernel.log");
    console_clear();
    console_write("mexOS installed. Remove the USB installer and reboot to test HDD boot.\n");
}

static void cmd_usbinfo(void)
{
	struct usb_system_info info;
	memset(&info, 0, sizeof(info));
	if (usb_controller_get_info(&info) != 0)
	{
		console_write("Failed to retrieve USB controller information.\n");
		return;
	}

	console_write("USB CONTROLLER INFORMATION:\n");

	for (uint32_t i = 0; i < info.controller_count; i++)
	{
		const struct usb_controller_info* ctrl = &info.controllers[i];
		console_write("Controller ");
		console_write_dec(i);
		console_write(": Type: ");

		if (ctrl->type == USB_CONTROLLER_UHCI)
		{
			console_write("UHCI");
		}
		else if (ctrl->type == USB_CONTROLLER_EHCI)
		{
			console_write("EHCI");
		}
		else
		{
			console_write("Unknown");
		}

		console_write(", Ports: ");

		for (uint32_t j = 0; j < ctrl->port_count; j++)
		{
			if (ctrl->connected_ports & (1u << j))
			{
				console_write("  Port ");
				console_write_dec(j);
				console_write(": Connected\n");
			}
		}
	}
}

static void cmd_usbreset(const uint32_t controller, const uint8_t port)
{
	if (usb_controller_reset_port(controller, port))
	{
		console_write("USB port reset successfully.\n");
	}
	else
	{
		console_write("Failed to reset USB port.\n");
	}
}

static void cmd_usbeject(const uint32_t controller, const uint8_t port)
{
	if (usb_controller_eject_device(controller, port))
	{
		console_write("USB device ejected successfully.\n");
	}
	else
	{
		console_write("Failed to eject USB device.\n");
	}
}

NORETURN static void cmd_shutdown(void)
{
    log_info("Shutdown initiated by user");
    console_write("Shutting down...\n");

    log_save("/var/log/kernel.log");
    fs_sync();

    ahci_shutdown();
    ata_shutdown();
    keyboard_shutdown();

    console_write("Attempting ACPI shutdown\n");
    if (acpi_shutdown())
    {
        io_wait();
    }

    console_write("Attempting QEMU ACPI shutdown\n");
    outw(ACPI_QEMU_SHUTDOWN_PORT, ACPI_QEMU_SHUTDOWN_CMD);

    console_write("Attempting Bochs ACPI shutdown\n");
    outw(ACPI_BOCHS_SHUTDOWN_PORT, ACPI_BOCHS_SHUTDOWN_CMD);

    console_write("Attempting VirtualBox ACPI shutdown\n");
    outw(ACPI_VBOX_SHUTDOWN_PORT, ACPI_VBOX_SHUTDOWN_CMD);

    vesa_shutdown();
    pmm_shutdown();
    vmm_shutdown();
    heap_shutdown();

    log_warn("ACPI shutdown failed, halting CPU");
    console_write("ACPI shutdown failed, halting CPU\n");
    cli();
    console_write("System halted. You may power off now.\n");
    while (1)
    {
        hlt();
    }
}

NORETURN static void cmd_reboot(void)
{
    log_info("Reboot initiated by user");
    console_write("Rebooting...\n");
    log_save("/var/log/kernel.log");
    fs_sync();

    log_info("Attempting to reset ACPI");
    if (acpi_reset())
    {
        io_wait();
    }

    log_info("Waiting for keyboard controller");
    uint8_t status;
    uint32_t timeout = 100000;
    do
    {
        status = inb(KEYBOARD_STATUS_PORT);
        timeout--;
    } while ((status & 0x02) && timeout > 0);

    log_info("Sending reset command to keyboard controller");
    outb(KEYBOARD_STATUS_PORT, 0xFE);
    io_wait();

    log_warn("Keyboard reset failed, halting CPU");
    console_write("Forcing hardware reset...\n");

    struct
    {
        uint16_t limit;
        uint32_t base;
    } PACKED null_idt = { .limit = 0, .base = 0};

    ASM_V("lidt %0" : : "m"(null_idt));
    ASM_V("int $0x03");

    cli();
    while (1)
    {
        hlt();
    }
}

static void cmd_edit(const int argc, char* argv[])
{
    if (argc < 2)
    {
        console_write("edit: missing file operand\n");
        return;
    }

    const char* filename = argv[1];
    uint8_t mode = EDITOR_MODE_TEXT;

    const char* ext = filename;
    while (*ext) ext++;
    while (ext > filename && *ext != '.') ext--;

    if (strcmp(ext, ".bas") == 0 || strcmp(ext, ".BAS") == 0)
    {
        mode = EDITOR_MODE_BASIC;
    }

    if (editor_open(filename, mode) == 0)
    {
        editor_run();
    }
}

static void cmd_write(const int argc, char* argv[])
{
    if (argc < 3)
    {
        console_write("write: usage: write <file> <text>\n");
        return;
    }

    const char* filename = argv[1];

    if (!fs_exists(filename))
    {
        const int ret = fs_create_file(filename);
        if (ret != FS_ERR_OK)
        {
            console_write("write: cannot create file\n");
            return;
        }
    }
    else if (fs_is_dir(filename))
    {
        console_write("write: is a directory\n");
        return;
    }

    char content[FS_MAX_FILE_SIZE];
    uint32_t pos = 0;

    for (int i = 2; i < argc && pos < FS_MAX_FILE_SIZE - 2; i++)
    {
        const uint32_t len = strlen(argv[i]);
        if (pos + len + 1 >= FS_MAX_FILE_SIZE)
        {
            break;
        }
        if (i > 2)
        {
            content[pos++] = ' ';
        }
        memcpy(content + pos, argv[i], len);
        pos += len;
    }
    content[pos++] = '\n';
    content[pos] = '\0';

    fs_write(filename, content, pos);
}

static void cmd_cpu(void)
{
    const uint32_t total_ticks = sched_get_window_ticks();
    if (total_ticks == 0)
    {
        console_write("No CPU data yet.\n");
        return;
    }

    console_write("PID  CPU%   STATE\n");
    console_write("------------------\n");

    const struct task* t = sched_get_task_list();
    while (t)
    {
        uint32_t cpu_percent = 0;

        if (t->window_ticks > 0)
        {
            cpu_percent = (t->window_ticks * 100) / total_ticks;
        }

        console_write_dec(t->pid);
        console_write("   ");

        console_write_dec(cpu_percent);
        console_write("%   ");
        console_write(task_state_to_string(t->state));
        console_write("\n");
        t = t->next;
    }

    const struct task* idle = sched_get_idle_task();
    if (idle)
    {
        const uint32_t idle_percent = (idle->window_ticks * 100) / total_ticks;

        console_write("\nTotal CPU used: ");
        console_write_dec(100 - idle_percent);
        console_write("%\n");
    }
}

static void cmd_sysmon(void)
{
    sysmon_print_summary();
}

static void cmd_trace(void)
{
    debug_print_trace();
}

static void cmd_clear_trace(void)
{
    debug_clear_trace();
}

static void cmd_memdump(const int argc, char* argv[])
{
    if (argc < 2)
    {
        console_write("memdump: usage: memdump <address> [count]\n");
        return;
    }

    uint32_t addr = 0;
    for (size_t i = 0; argv[1][i] != '\0'; i++)
    {
        const char c = argv[1][i];
        if (c >= '0' && c <= '9')
        {
            addr = addr * 16 + (c - '0');
        }
        else if (c >= 'a' && c <= 'f')
        {
            addr = addr * 16 + (c - 'a' + 10);
        }
        else if (c >= 'A' && c <= 'F')
        {
            addr = addr * 16 + (c - 'A' + 10);
        }
    }

    uint32_t count = 16;
    if (argc >= 3)
    {
        count = 0;
        for (size_t i = 0; argv[2][i] >= '0' && argv[2][i] <= '9'; i++)
        {
            count = (count * 10) + (argv[2][i] - '0');
        }
    }

    debug_dump_memory(PTR_FROM_U32_TYPED(uint32_t, addr), count);
}

static void cmd_register_dump(const uint32_t eax, const uint32_t ebx, const uint32_t ecx,
                              const uint32_t edx, const uint32_t esi, const uint32_t edi,
                              const uint32_t ebp, const uint32_t esp, const uint32_t eip)
{
    debug_dump_registers(eax, ebx, ecx, edx, esi, edi, ebp, esp, eip);
}

static void cmd_basic(void)
{
    basic_interactive_mode();
    console_write("\nExited BASIC interpreter\n");
}

static void cmd_basic_script(const int argc, char* argv[])
{
	if (argc < 2)
	{
		console_write("basic: missing script file operand\n");
		return;
	}

	const char* filename = argv[1];
	if (!fs_exists(filename))
	{
		console_write("basic: script file not found\n");
		return;
	}

	basic_script_mode(filename);
}

static void cmd_spawn(const int argc, char* argv[])
{
    char* spawn_argv[MAX_ARGS];
    const char* command = INITRD_INIT_PATH;
    int spawn_argc = 1;

    spawn_argv[0] = (char*)INITRD_INIT_PATH;
    if (argc > 1)
    {
        command = argv[1];
        spawn_argc = argc - 1;
        for (int i = 0; i < spawn_argc; i++)
        {
            spawn_argv[i] = argv[i + 1];
        }
    }

    char resolved_path[FS_MAX_PATH];
    if (!shell_resolve_program_path(command, resolved_path))
    {
        console_write("spawn: executable not found\n");
        return;
    }

    struct task* t = NULL;
    if (!shell_spawn_user_program(resolved_path, spawn_argc, spawn_argv, VTERM_INIT, false, &t) || !t)
    {
        console_write("Error: Failed to spawn user program\n");
        return;
    }

    if (strcmp(resolved_path, INITRD_INIT_PATH) == 0)
    {
        log_info("User init spawned");
    }

    console_write("Created user task with PID ");
    console_write_dec(t->pid);
    console_write(" on terminal 1 (Ctrl+F2 to view)\n");
}

struct task* shell_spawn_init_process(const uint8_t terminal_id)
{
    console_write("Loading /bin/init from VFS...\n");

    char* argv[] = { (char*)INITRD_INIT_PATH };
    struct task* t = NULL;
    if (!shell_spawn_user_program(INITRD_INIT_PATH, 1, argv, terminal_id, false, &t) || !t)
    {
        console_write("Error: Failed to load /bin/init\n");
        return NULL;
    }

    console_write("Entry point: 0x");
    char hex[9];
    const uint32_t entry = t->user_entry;
    for (int i = 7; i >= 0; i--)
    {
        const uint8_t nibble = (entry >> (i * 4)) & 0xF;
        hex[7 - i] = nibble < 10 ? '0' + nibble : 'A' + nibble - 10;
    }
    hex[8] = '\0';
    console_write(hex);
    console_write("\n");

    log_info("User init spawned");
    return t;
}

static void cmd_tty(const int argc, char* argv[])
{
    if (argc < 2)
    {
        console_write("Current terminal: ");
        console_write_dec(vterm_get_active_id());
        console_write("\n");
        console_write("Terminals:\n");
        for (int i = 0; i < VTERM_MAX_COUNT; i++)
        {
            const struct vterm* vt = vterm_get(i);
            console_write("  ");
            console_write_dec(i);
            console_write(": ");
            console_write(vt->name);
            if (vt->owner_pid >= 0)
            {
                console_write(" (PID ");
                console_write_dec(vt->owner_pid);
                console_write(")");
            }
            if (vt->active)
            {
                console_write(" [active]");
            }
            console_write("\n");
        }
        console_write("Use Ctrl+F1-F4 to switch, or 'tty N'\n");
        return;
    }

    const int term_id = argv[1][0] - '0';
    if (term_id >= 0 && term_id < VTERM_MAX_COUNT)
    {
        vterm_switch(term_id);
    }
    else
    {
        console_write("Invalid terminal ID (0-3)\n");
    }
}

NORETURN static void fork_test_child(void)
{
    console_write("[child] Child process running\n");
    for (int i = 0; i < 3; i++)
    {
        console_write("[child] tick ");
        console_write_dec(i);
        console_write("\n");
        DEBUG_BUSY_WAIT_LOG(1000000);
    }
    console_write("[child] Child exiting\n");
    const struct task* t = sched_get_current();
    if (t)
    {
        task_exit(t->id, 0);
    }
    while (1) { hlt(); }
}

static void cmd_forktest(void)
{
    console_write("Creating fork test task...\n");
    const struct task* t = task_create(fork_test_child, TASK_PRIORITY_NORMAL, true);
    if (t)
    {
        console_write("Created test task with PID ");
        console_write_dec(t->pid);
        console_write("\n");
    }
    else
    {
        console_write("Failed to create test task\n");
    }
}

static void cmd_dashboard(void)
{
    tui_init();
    tui_run_app();
}

static void cmd_trigger_panic(void)
{
    log_info("Panic command triggered by user");
    // cause kernel panic...
    struct dummy { int a; };
    const struct dummy* dptr = PTR_FROM_U32_TYPED_STRICT(struct dummy, 0xAABBCCDD);
    UNUSED(dptr, "Triggering kernel panic for testing purposes");
}

static void cmd_alloc(void)
{
    for (int i = 0; i < 64; i++)
    {
        if (memtest_ptrs[i] == NULL)
        {
            memtest_ptrs[i] = kmalloc(4096);
            if (memtest_ptrs[i] == NULL)
            {
                console_write("Memory allocation failed at block ");
                console_write_dec(i);
                console_write("\n");
                return;
            }
        }
    }
    console_write("Allocated 64 blocks of 4KB each\n");
}

static void cmd_free(void)
{
    for (int i = 0; i < 64; i++)
    {
        if (memtest_ptrs[i])
        {
            kfree(memtest_ptrs[i]);
            memtest_ptrs[i] = NULL;
        }
    }
    console_write("Freed 64 blocks of 4KB each\n");
}

static void cmd_get_log_stats(void)
{
    log_stats();
}

static void cmd_who_am_i(void)
{
    const kernel_user_id* uid = get_current_user();
    if (!uid)
    {
        console_write("No user id found\n");
        return;
    }

    console_write("User: ");
    console_write(uid->username);
    console_write(" UID: ");
    console_write_dec(uid->uid);

    const kernel_group_id* gid = get_current_group();
    if (gid)
    {
        console_write(" Group: ");
        console_write(gid->name);
        console_write(" GID: ");
        console_write_dec(gid->gid);
    }

    console_write(current_user_has_perm(KERNEL_PERM_ADMIN) ? " (admin)" : " (user)");
    console_write("\n");
}

static void cmd_login(const int argc, char* argv[])
{
    if (argc < 3)
    {
        console_write("login: usage: login <username> <password>\n");
        return;
    }

    kernel_user_map* map = perm_get_active_map();
    kernel_user_id* u = user_map_find_user_by_name(map, argv[1]);

    if (!u || strcmp(u->password, argv[2]) != 0)
    {
        console_write("login: invalid username or password\n");
        return;
    }

    set_user_id(u);

    if (map)
    {
        kernel_group_id* g = user_map_find_group_by_name(map, u->username);
        if (g)
        {
            set_group_id(g);
        }
    }

    console_write("Logged in as ");
    console_write(u->username);
    console_write(": ");
    console_write_dec(u->uid);
    console_write("\n");
}

static void cmd_logout(void)
{
    const kernel_user_id* uid = get_current_user();
    if (!uid)
    {
        console_write("No user id found\n");
        return;
    }

    const kernel_user_map* map = perm_get_active_map();
	if (!map)
	{
		console_write("No active map available\n");
		return;
	}

	for (uint32_t i = 0; i < map->user_count; i++)
	{
		if (map->users[i] && map->users[i]->uid == uid->uid)
		{
			set_user_id(NULL);
			set_group_id(NULL);
			console_write("Logged out user ");
			console_write(uid->username);
			console_write("\n");
			return;
		}
	}
}

static bool require_admin(const char* cmd_name)
{
    if (!current_user_has_perm(KERNEL_PERM_ADMIN))
    {
        console_write(cmd_name);
        console_write(": permission denied (admin only)\n");
        return false;
    }
    return true;
}

static void cmd_clear_log(void)
{
    log_clear();
    console_write("System log cleared\n");
}

static void cmd_test(const int argc, char* argv[])
{
    if (argc < 2)
    {
        size_t count = 0;
        const test_registry_entry* registry = test_get_registry(&count);

        console_write("Usage: test <command>\n");
        console_write("Commands:\n");
        console_write("  all            - Run all test suites\n");
        console_write("  list           - List available suites\n");
        console_write("  <suite>        - Run a specific suite\n");
        console_write("  <suite> <test> - Run a specific test\n");

        console_write("\nSuites: ");

        for (size_t i = 0; i < count; i++)
        {
            console_write(registry[i].name);

            if (i != count - 1)
            {
                console_write(", ");
            }
        }

        console_write("\n");
        return;
    }

    if (strcmp(argv[1], "all") == 0)
    {
        run_all_tests_console();
        return;
    }

    if (strcmp(argv[1], "list") == 0)
    {
        size_t count = 0;
        uint32_t total_tests = 0;
        char buffer[16];

        const test_registry_entry* registry = test_get_registry(&count);

        console_write("Available test suites:\n");

        for (size_t i = 0; i < count; i++)
        {
            const struct test_suite* suite = registry[i].get_suite();

            console_set_color(VGA_LIGHT_CYAN, VGA_BLACK);
            console_write("  ");
            console_write(registry[i].name);

            size_t len = strlen(registry[i].name);
            while (len++ < 10)
            {
                console_write(" ");
            }

            console_set_color(VGA_LIGHT_GREY, VGA_BLACK);
            console_write("- ");
            console_write(registry[i].description);
            console_write(" (");

            itoa((int)suite->count, buffer, 10);
            console_write(buffer);
            console_write(" tests)\n");

            total_tests += suite->count;
        }

        console_write("\nTotal: ");
        itoa((int)total_tests, buffer, 10);
        console_write(buffer);
        console_write(" unit tests\n");
        return;
    }

    if (argc == 2)
    {
        if (test_get_suite_by_name(argv[1]))
        {
            run_suite_console(argv[1]);
        }
        else
        {
            console_write("Unknown test suite: ");
            console_write(argv[1]);
            console_write("\nUse 'test list' to see available suites.\n");
        }

        return;
    }

    struct test_suite* suite = test_get_suite_by_name(argv[1]);
    if (!suite)
    {
        console_write("Unknown test suite: ");
        console_write(argv[1]);
        console_write("\n");
        return;
    }

    run_single_test_console(argv[1], argv[2]);
}

static void cmd_unknown(const char* cmd)
{
    console_write("Unknown command: ");
    console_write(cmd);
    console_write("\nType 'help' for available commands.\n");
}

static void cmd_date(void)
{
    const struct rtc_time date = rtc_get_timestamp();

    console_write_dec(date.year);
    console_putchar('-');
    console_write_dec(date.month);
    console_putchar('-');
    console_write_dec(date.day);
    console_putchar(' ');
    console_write_dec(date.hour);
    console_putchar(':');
    console_write_dec(date.minute);
    console_putchar(':');
    console_write_dec(date.second);
    console_putchar('\n');
}

static void cmd_pci_list_devices(void)
{
    pci_list_devices();
}

static bool cmd_net_parse_ipv4(const char* text, uint32_t* address)
{
    uint32_t result = 0;

    for (uint32_t octet_index = 0; octet_index < 4; octet_index++)
    {
        if (*text < '0' || *text > '9')
        {
            return false;
        }

        uint32_t octet = 0;
        do
        {
            octet = octet * 10U + (uint32_t)(*text - '0');
            if (octet > 255U)
            {
                return false;
            }
            text++;
        } while (*text >= '0' && *text <= '9');

        result = (result << 8) | octet;
        if (octet_index < 3)
        {
            if (*text != '.')
            {
                return false;
            }
            text++;
        }
        else if (*text != '\0')
        {
            return false;
        }
    }

    *address = result;
    return true;
}

static void cmd_net_loopback(void)
{
    if (!network_is_present() || !yukon2_init())
    {
        console_write("net loopback: no network interface present\n");
        return;
    }

    uint16_t bmcr = 0;
    if (!yukon2_phy_read(0x00, &bmcr))
    {
        console_write("net loopback: PHY_CTRL read failed\n");
        return;
    }

    const uint16_t saved_bmcr = bmcr;

    bmcr |= (1u << 14);
    bmcr |= (1u << 8);
    if (!yukon2_phy_write(0x00, bmcr))
    {
        console_write("net loopback: PHY_CTRL write failed\n");
        return;
    }
    console_write("net loopback: PHY loopback enabled (BMCR=0x");
    console_write_hex(bmcr);
    console_write(")\n");

    network_debug_status_t before;
    if (!network_get_debug_status(&before))
    {
        console_write("net loopback: debug status read failed\n");
        yukon2_phy_write(0x00, saved_bmcr);
        return;
    }

    /* Build a minimal ethernet frame addressed to broadcast:
     *   dst MAC = ff:ff:ff:ff:ff:ff
     *   src MAC = whatever (the driver will fill it, but we don't have
     *             a get-mac helper in the send path, so put a dummy)
     *   ethertype = 0x88B5 (Local Experimental, ignored by the stack)
     *   payload = 64 bytes of 0xAA
     */
    uint8_t frame[64];
    memset(frame, 0xAA, sizeof(frame));
    memset(frame, 0xFF, 6);                 /* dst = broadcast */
    frame[6] = 0x02; frame[7] = 0; frame[8] = 0; frame[9] = 0; frame[10] = 0; frame[11] = 0x01;
    frame[12] = 0x88;                       /* ethertype high */
    frame[13] = 0xB5;                       /* ethertype low */

    for (int i = 0; i < 5; i++)
    {
        if (!network_send(frame, sizeof(frame)))
        {
            console_write("net loopback: send failed at iteration ");
            console_write_dec(i);
            console_write("\n");
            break;
        }
    }

    for (int i = 0; i < 100; i++)
    {
        network_poll();
        for (int j = 0; j < 1000; j++)
        {
            io_wait();
        }
    }

    network_debug_status_t after;
    if (!network_get_debug_status(&after))
    {
        console_write("net loopback: debug status read failed\n");
        yukon2_phy_write(0x00, saved_bmcr);
        return;
    }

    console_write("net loopback: results\n");
    console_write("  TX submitted:  ");
    console_write_dec(after.tx_submit_count - before.tx_submit_count);
    console_write("\n  TX completed:  ");
    console_write_dec(after.tx_complete_count - before.tx_complete_count);
    console_write("\n  RX status:     ");
    console_write_dec(after.rx_status_count - before.rx_status_count);
    console_write("\n  RX valid:      ");
    console_write_dec(after.rx_valid_count - before.rx_valid_count);
    console_write("\n  MAC RX uni:    ");
    console_write_dec(after.mac_rx_unicast_count - before.mac_rx_unicast_count);
    console_write("\n  MAC RX bcast:  ");
    console_write_dec(after.mac_rx_broadcast_count - before.mac_rx_broadcast_count);
    console_write("\n  MAC RX fifo ov:");
    console_write_dec(after.mac_rx_fifo_overflow_count - before.mac_rx_fifo_overflow_count);
    console_write("\n");

    if (!yukon2_phy_write(0x00, saved_bmcr))
    {
        console_write("net loopback: failed to restore BMCR\n");
    }
    else
    {
        console_write("net loopback: PHY loopback disabled\n");
    }
}

static void cmd_net(const int argc, char** argv)
{
    if (argc == 2 && strcmp(argv[1], "debug") == 0)
    {
        network_debug_status_t nic;
        if (!network_get_debug_status(&nic))
        {
            console_write("net debug: Yukon-II diagnostics are unavailable\n");
            return;
        }

        const net_stack_debug_stats_t stack = net_stack_get_debug_stats();
        console_write("Yukon-II receive diagnostics\nPoll calls: ");
        console_write_dec(nic.poll_count);
        console_write("\nStatus entries: ");
        console_write_dec(nic.status_count);
        console_write("\nRX status entries: ");
        console_write_dec(nic.rx_status_count);
        console_write("\nValid RX frames: ");
        console_write_dec(nic.rx_valid_count);
        console_write("\nBad RX lengths: ");
        console_write_dec(nic.rx_bad_length_count);
        console_write("\nStack frames: ");
        console_write_dec(stack.frames_received);
        console_write("\nARP frames: ");
        console_write_dec(stack.arp_frames);
        console_write("\nARP requests: ");
        console_write_dec(stack.arp_requests);
        console_write("\nARP requests for this IP: ");
        console_write_dec(stack.arp_requests_for_us);
        console_write("\nARP replies queued/failed: ");
        console_write_dec(stack.arp_replies_queued);
        console_putchar('/');
        console_write_dec(stack.arp_replies_failed);
        console_write("\nTX submitted/completed: ");
        console_write_dec(nic.tx_submit_count);
        console_putchar('/');
        console_write_dec(nic.tx_complete_count);
        console_write("\nLast status opcode/length/status: ");
        console_write_hex(nic.last_status_opcode);
        console_putchar('/');
        console_write_dec(nic.last_status_length);
        console_putchar('/');
        console_write_hex(nic.last_status);
        console_write("\nStatus consumer / status hardware put / pending opcode: ");
        console_write_dec(nic.status_consumer);
        console_putchar('/');
        console_write_dec(nic.status_put_index);
        console_putchar('/');
        console_write_hex(nic.status_pending_opcode);
        console_write("\nRX prefetch GET / PUT / software producer: ");
        console_write_dec(nic.rx_get_index);
        console_putchar('/');
        console_write_dec(nic.rx_put_index);
        console_putchar('/');
        console_write_dec(nic.rx_producer);
        console_write("\nRX queue CSR / GMAC control: ");
        console_write_hex(nic.rx_queue_csr);
        console_putchar('/');
        console_write_hex(nic.gmac_control);
        console_write("\nMAC RX unicast / broadcast / FIFO overflow counters: ");
        console_write_dec(nic.mac_rx_unicast_count);
        console_putchar('/');
        console_write_dec(nic.mac_rx_broadcast_count);
        console_putchar('/');
        console_write_dec(nic.mac_rx_fifo_overflow_count);
        console_write("\nPHY status / SMI control: ");
        console_write_hex(nic.phy_status);
        console_putchar('/');
        console_write_hex(nic.phy_smi_control);
		console_write("\nRX prefetch CTRL: ");
		console_write_hex(nic.pref_ctrl_r1);
		console_write("\nXA1 queue CSR: ");
		console_write_hex(nic.q_xa1_csr);
		console_write("\nGM_RX_CTRL / GM_TX_CTRL / GM_SERIAL_MODE: ");
		console_write_hex(nic.gmac_rx_ctrl);
		console_putchar('/');
		console_write_hex(nic.gmac_tx_ctrl);
		console_putchar('/');
		console_write_hex(nic.gmac_serial);
		console_write("\nPHY CTRL readback / ANAR readback: ");
		console_write_hex(nic.phy_ctrl_read);
		console_putchar('/');
		console_write_hex(nic.phy_anar_read);
		console_write("\nTX prefetch GET / PUT: ");
		console_write_dec(nic.tx_get_index);
		console_putchar('/');
		console_write_dec(nic.tx_put_index);
		console_write("\nTX prefetch CTRL: ");
		console_write_hex(nic.pref_ctrl_xa1);
		console_write("\nRB_CTRL RX / TX: ");
		console_write_hex(nic.rb_ctrl_r1);
		console_putchar('/');
		console_write_hex(nic.rb_ctrl_xa1);
		console_write("\nRB_WP / RB_RP RX: ");
		console_write_hex(nic.rb_wp_r1);
		console_putchar('/');
		console_write_hex(nic.rb_rp_r1);
		console_write("\nRB_WP / RB_RP TX: ");
		console_write_hex(nic.rb_wp_xa1);
		console_putchar('/');
		console_write_hex(nic.rb_rp_xa1);
        console_write("\nLast ARP sender/target IP: ");
        console_write_dec((stack.last_arp_sender_ip >> 24) & 0xFF);
        console_putchar('.');
        console_write_dec((stack.last_arp_sender_ip >> 16) & 0xFF);
        console_putchar('.');
        console_write_dec((stack.last_arp_sender_ip >> 8) & 0xFF);
        console_putchar('.');
        console_write_dec(stack.last_arp_sender_ip & 0xFF);
        console_putchar('/');
        console_write_dec((stack.last_arp_target_ip >> 24) & 0xFF);
        console_putchar('.');
        console_write_dec((stack.last_arp_target_ip >> 16) & 0xFF);
        console_putchar('.');
        console_write_dec((stack.last_arp_target_ip >> 8) & 0xFF);
        console_putchar('.');
        console_write_dec(stack.last_arp_target_ip & 0xFF);
        console_putchar('\n');
        return;
    }

	if (argc == 2 && strcmp(argv[1], "loopback") == 0)
	{
		cmd_net_loopback();
		return;
	}

    if ((argc == 4 || argc == 5) && strcmp(argv[1], "set") == 0)
    {
        if (!require_admin("net"))
        {
            return;
        }
        if (!network_is_present())
        {
            console_write("net: no network interface detected\n");
            return;
        }

        struct net_stack_config config = net_stack_get_config();
        if (argc == 5)
        {
            if (!cmd_net_parse_ipv4(argv[2], &config.ip_address) ||
                !cmd_net_parse_ipv4(argv[3], &config.subnet_mask) ||
                !cmd_net_parse_ipv4(argv[4], &config.gateway))
            {
                console_write("net: invalid IPv4 address\n");
                return;
            }
        }
        else
        {
            uint32_t address;
            if (!cmd_net_parse_ipv4(argv[3], &address))
            {
                console_write("net: invalid IPv4 address\n");
                return;
            }
            if (strcmp(argv[2], "ip") == 0)
            {
                config.ip_address = address;
            }
            else if (strcmp(argv[2], "subnet") == 0 || strcmp(argv[2], "mask") == 0)
            {
                config.subnet_mask = address;
            }
            else if (strcmp(argv[2], "gateway") == 0)
            {
                config.gateway = address;
            }
            else
            {
                console_write("usage: net set IP MASK GATEWAY | net set {ip|subnet|gateway} ADDRESS\n");
                return;
            }
        }

        const uint32_t inverse_mask = ~config.subnet_mask;
        if (config.ip_address == 0 || config.subnet_mask == 0 ||
            (inverse_mask & (inverse_mask + 1U)) != 0)
        {
            console_write("net: invalid IPv4 configuration or subnet mask\n");
            return;
        }
        net_stack_set_ip_config(config.ip_address, config.subnet_mask, config.gateway);
        console_write("Network configuration updated.\n");
        return;
    }
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "status") != 0))
    {
		console_write("usage: net [status|debug|loopback] | net set IP MASK GATEWAY | net set {ip|subnet|gateway} ADDRESS\n");
        return;
    }

    if (!network_is_present())
    {
        console_write("No network interface detected.\n");
        return;
    }

    const struct net_stack_config config = net_stack_get_config();
    uint8_t mac_address[6];
    if (!network_get_mac_address(mac_address))
    {
        console_write("Network interface status is unavailable.\n");
        return;
    }

    console_write("Network interface status\nMAC address: ");
    for (uint32_t i = 0; i < 6; i++)
    {
        if (i != 0)
        {
            console_putchar(':');
        }
        const char hex[] = "0123456789abcdef";
        console_putchar(hex[mac_address[i] >> 4]);
        console_putchar(hex[mac_address[i] & 0x0F]);
    }

    console_write("\nIPv4 address: ");
    console_write_dec((config.ip_address >> 24) & 0xFF);
    console_putchar('.');
    console_write_dec((config.ip_address >> 16) & 0xFF);
    console_putchar('.');
    console_write_dec((config.ip_address >> 8) & 0xFF);
    console_putchar('.');
    console_write_dec(config.ip_address & 0xFF);

    console_write("\nSubnet mask: ");
    console_write_dec((config.subnet_mask >> 24) & 0xFF);
    console_putchar('.');
    console_write_dec((config.subnet_mask >> 16) & 0xFF);
    console_putchar('.');
    console_write_dec((config.subnet_mask >> 8) & 0xFF);
    console_putchar('.');
    console_write_dec(config.subnet_mask & 0xFF);

    console_write("\nGateway: ");
    console_write_dec((config.gateway >> 24) & 0xFF);
    console_putchar('.');
    console_write_dec((config.gateway >> 16) & 0xFF);
    console_putchar('.');
    console_write_dec((config.gateway >> 8) & 0xFF);
    console_putchar('.');
    console_write_dec(config.gateway & 0xFF);
    console_putchar('\n');
}

#define SIMPLE_CMD(wrapper, realfn) \
    static void wrapper(int argc, char** argv) { UNUSED(argc); UNUSED(argv); realfn(); }

SIMPLE_CMD(h_help,     cmd_help)
SIMPLE_CMD(h_clear,    cmd_clear)
SIMPLE_CMD(h_ps,       cmd_ps)
SIMPLE_CMD(h_pwd,      cmd_pwd)
SIMPLE_CMD(h_log,      cmd_log)
SIMPLE_CMD(h_logstats, cmd_get_log_stats)
SIMPLE_CMD(h_logcl,    cmd_clear_log)
SIMPLE_CMD(h_clcache,  cmd_clear_cache)
SIMPLE_CMD(h_shutdown, cmd_shutdown)
SIMPLE_CMD(h_reboot,   cmd_reboot)
SIMPLE_CMD(h_cpu,      cmd_cpu)
SIMPLE_CMD(h_sysmon,   cmd_sysmon)
SIMPLE_CMD(h_trace,    cmd_trace)
SIMPLE_CMD(h_clrtrace, cmd_clear_trace)
SIMPLE_CMD(h_version,  cmd_version)
SIMPLE_CMD(h_mem,      cmd_mem)
SIMPLE_CMD(h_defrag,   cmd_defrag)
SIMPLE_CMD(h_basic,    cmd_basic)
SIMPLE_CMD(h_forktest, cmd_forktest)
SIMPLE_CMD(h_sync,     cmd_sync)
SIMPLE_CMD(h_diskinfo, cmd_diskinfo)
SIMPLE_CMD(h_uptime,   cmd_uptime)
SIMPLE_CMD(h_disksetup,cmd_disksetup)
SIMPLE_CMD(h_panic,    cmd_trigger_panic)
SIMPLE_CMD(h_memtest,  cmd_alloc)
SIMPLE_CMD(h_memfree,  cmd_free)
SIMPLE_CMD(h_date,     cmd_date)
SIMPLE_CMD(h_pci,      cmd_pci_list_devices)
SIMPLE_CMD(h_whoami,   cmd_who_am_i)
SIMPLE_CMD(h_logout,   cmd_logout)
SIMPLE_CMD(h_dash,     cmd_dashboard)

static void h_echo(const int argc, char** argv) { cmd_echo(argc, argv); }
static void h_ls(const int argc, char** argv) { cmd_ls(argc, argv); }
static void h_cat(const int argc, char** argv) { cmd_cat(argc, argv); }
static void h_cd(const int argc, char** argv) { cmd_cd(argc, argv); }
static void h_mkdir(const int argc, char** argv) { cmd_mkdir(argc, argv); }
static void h_rmdir(const int argc, char** argv) { cmd_rmdir(argc, argv); }
static void h_rm(const int argc, char** argv) { cmd_rm(argc, argv); }
static void h_touch(const int argc, char** argv) { cmd_touch(argc, argv); }
static void h_edit(const int argc, char** argv) { cmd_edit(argc, argv); }
static void h_write(const int argc, char** argv) { cmd_write(argc, argv); }
static void h_memdump(const int argc, char** argv) { cmd_memdump(argc, argv); }
static void h_spawn(const int argc, char** argv) { cmd_spawn(argc, argv); }
static void h_tty(const int argc, char** argv) { cmd_tty(argc, argv); }
static void h_login(const int argc, char** argv) { cmd_login(argc, argv); }
static void h_test(const int argc, char** argv) { cmd_test(argc, argv); }
static void h_net(const int argc, char** argv) { cmd_net(argc, argv); }
static void h_basic_script(const int argc, char** argv) { cmd_basic_script(argc, argv); }

static void h_usb(const int argc, char **argv)
{
	if (argc != 4)
	{
		console_write("Usage: usb <controller> <port> <reset|eject>\n");
		return;
	}

	char *endptr = NULL;
	const long_t controller = strtol(argv[1], &endptr, 10);
	if (endptr == argv[1] || *endptr != '\0' ||
		controller < 0 || (uint64_t)controller > UINT32_MAX)
	{
		console_write("usb: invalid controller number\n");
		return;
	}

	const long_t port = strtol(argv[2], &endptr, 10);
	if (endptr == argv[2] || *endptr != '\0' ||
		port < 0 || port > UINT8_MAX)
	{
		console_write("usb: invalid port number\n");
		return;
	}

	if (strcmp(argv[3], "reset") == 0)
	{
		cmd_usbreset((uint32_t)controller, (uint8_t)port);
	}
	else if (strcmp(argv[3], "eject") == 0)
	{
		cmd_usbeject((uint32_t)controller, (uint8_t)port);
	}
	else
	{
		console_write("usb: invalid operation; use 'reset' or 'eject'\n");
	}
}

static void h_kill(const int argc, char** argv)
{
    if (argc < 2)
    {
        console_write("kill: missing PID operand\n");
        return;
    }

    pid_t pid = 0;
    for (size_t i = 0; i < strlen(argv[1]); i++)
    {
        if (argv[1][i] < '0' || argv[1][i] > '9')
        {
            console_write("kill: invalid PID\n");
            return;
        }
        pid = (pid * 10) + (argv[1][i] - '0');
    }
    cmd_kill(pid);
}

static void h_registers(const int argc, char** argv)
{
    UNUSED(argc);
    UNUSED(argv);
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, esp, eip;
    arch_get_registers(&eax, &ebx, &ecx, &edx, &esi, &edi, &ebp, &esp, &eip);
    cmd_register_dump(eax, ebx, ecx, edx, esi, edi, ebp, esp, eip);
}

MEMO("renamed from edit to kedit to not clash with user space binaries which we load into kernel console, but we could also make the CMD_FLAG overridable (or remove in the future")
static const cmd_entry_t g_commands[] = {
    { .name = "help",       .handler = h_help,       .flags = CMD_FLAG_NONE },
    { .name = "clear",      .handler = h_clear,      .flags = CMD_FLAG_NONE },
    { .name = "ps",         .handler = h_ps,         .flags = CMD_FLAG_NONE },
    { .name = "kill",       .handler = h_kill,       .flags = CMD_FLAG_ADMIN },
    { .name = "mem",        .handler = h_mem,        .flags = CMD_FLAG_NONE },
    { .name = "defrag",     .handler = h_defrag,     .flags = CMD_FLAG_ADMIN },
    { .name = "echo",       .handler = h_echo,       .flags = CMD_FLAG_OVERRIDABLE },
    { .name = "uptime",     .handler = h_uptime,     .flags = CMD_FLAG_NONE },
    { .name = "version",    .handler = h_version,    .flags = CMD_FLAG_NONE },
    { .name = "ls",         .handler = h_ls,         .flags = CMD_FLAG_OVERRIDABLE },
    { .name = "cd",         .handler = h_cd,         .flags = CMD_FLAG_NONE },
    { .name = "pwd",        .handler = h_pwd,        .flags = CMD_FLAG_NONE },
    { .name = "cat",        .handler = h_cat,        .flags = CMD_FLAG_OVERRIDABLE },
    { .name = "mkdir",      .handler = h_mkdir,      .flags = CMD_FLAG_NONE },
    { .name = "rm",         .handler = h_rm,         .flags = CMD_FLAG_NONE },
    { .name = "rmdir",      .handler = h_rmdir,      .flags = CMD_FLAG_NONE },
    { .name = "touch",      .handler = h_touch,      .flags = CMD_FLAG_NONE },
    { .name = "kedit",      .handler = h_edit,       .flags = CMD_FLAG_NONE },
    { .name = "write",      .handler = h_write,      .flags = CMD_FLAG_NONE },
    { .name = "log",        .handler = h_log,        .flags = CMD_FLAG_NONE },
    { .name = "logstats",   .handler = h_logstats,   .flags = CMD_FLAG_NONE },
    { .name = "logcl",      .handler = h_logcl,      .flags = CMD_FLAG_NONE },
    { .name = "clcache",    .handler = h_clcache,    .flags = CMD_FLAG_NONE },
    { .name = "shutdown",   .handler = h_shutdown,   .flags = CMD_FLAG_ADMIN },
    { .name = "reboot",     .handler = h_reboot,     .flags = CMD_FLAG_ADMIN },
    { .name = "cpu",        .handler = h_cpu,        .flags = CMD_FLAG_NONE },
    { .name = "sysmon",     .handler = h_sysmon,     .flags = CMD_FLAG_NONE },
    { .name = "trace",      .handler = h_trace,      .flags = CMD_FLAG_NONE },
    { .name = "clrtrace",   .handler = h_clrtrace,   .flags = CMD_FLAG_NONE },
    { .name = "memdump",    .handler = h_memdump,    .flags = CMD_FLAG_NONE },
    { .name = "registers",  .handler = h_registers,  .flags = CMD_FLAG_NONE },
    { .name = "basic",      .handler = h_basic,      .flags = CMD_FLAG_NONE },
    { .name = "spawn",      .handler = h_spawn,      .flags = CMD_FLAG_NONE },
    { .name = "forktest",   .handler = h_forktest,   .flags = CMD_FLAG_ADMIN },
    { .name = "tty",        .handler = h_tty,        .flags = CMD_FLAG_NONE },
    { .name = "sync",       .handler = h_sync,       .flags = CMD_FLAG_NONE },
    { .name = "diskinfo",   .handler = h_diskinfo,   .flags = CMD_FLAG_NONE },
    { .name = "disksetup",  .handler = h_disksetup,  .flags = CMD_FLAG_ADMIN },
    { .name = "test",       .handler = h_test,       .flags = CMD_FLAG_NONE },
    { .name = "dash",       .handler = h_dash,       .flags = CMD_FLAG_NONE },
    { .name = "panic",      .handler = h_panic,      .flags = CMD_FLAG_ADMIN },
    { .name = "memtest",    .handler = h_memtest,    .flags = CMD_FLAG_ADMIN },
    { .name = "memfree",    .handler = h_memfree,    .flags = CMD_FLAG_ADMIN },
    { .name = "date",       .handler = h_date,       .flags = CMD_FLAG_NONE },
    { .name = "pci",        .handler = h_pci,        .flags = CMD_FLAG_NONE },
    { .name = "net",        .handler = h_net,        .flags = CMD_FLAG_NONE },
	{ .name = "usb",        .handler = h_usb,        .flags = CMD_FLAG_NONE },
    { .name = "whoami",     .handler = h_whoami,     .flags = CMD_FLAG_NONE },
    { .name = "login",      .handler = h_login,      .flags = CMD_FLAG_NONE },
    { .name = "logout",     .handler = h_logout,     .flags = CMD_FLAG_NONE },
    { .name = "basic_script", .handler = h_basic_script, .flags = CMD_FLAG_NONE },
};

#define CMD_COUNT (sizeof(g_commands) / sizeof(g_commands[0]))

void execute_command(char* cmd)
{
    char* argv[MAX_ARGS];
    const int argc = parse_args(cmd, argv);

    if (argc == 0)
    {
        return;
    }

    for (size_t i = 0; i < CMD_COUNT; i++)
    {
        if (strcmp(argv[0], g_commands[i].name) != 0)
        {
            continue;
        }

        if ((g_commands[i].flags & CMD_FLAG_OVERRIDABLE) &&
            shell_try_run_user_command(argc, argv))
        {
            return;
        }

        if ((g_commands[i].flags & CMD_FLAG_ADMIN) &&
            !require_admin(g_commands[i].name))
        {
            return;
        }

        g_commands[i].handler(argc, argv);
        return;
    }

    if (!shell_try_run_user_command(argc, argv))
    {
        cmd_unknown(argv[0]);
    }
}

void shell_init(void)
{
    cmd_pos = 0;
    memset(cmd_buffer, 0, CMD_BUFFER_SIZE);
    sysmon_init();
    debug_utils_init();
    basic_init();
    editor_init();
    log_info("Shell state initialized");
    log_info("System monitoring initialized");
    log_info("Debug utilities initialized");
    log_info("BASIC interpreter initialized");
    log_info("Editor initialized");
}

NORETURN void shell_run(void)
{
    shell_init();
    log_info("Shell started");
    console_write("\nmexOS Shell - Type 'help' for commands\n\n");
    shell_prompt();

    history_pos = (int32_t)history_count;
    memset(temp_buffer, 0, CMD_BUFFER_SIZE);

    while (1)
    {
        const unsigned char c = keyboard_getchar();

        if (c == '\n')
        {
            console_putchar('\n');
            cmd_buffer[cmd_pos] = '\0';
            if (cmd_buffer[0] != '\0')
            {
                history_add(cmd_buffer);
            }
            execute_command(cmd_buffer);
            cmd_pos = 0;
            memset(cmd_buffer, 0, CMD_BUFFER_SIZE);
            memset(temp_buffer, 0, CMD_BUFFER_SIZE);
            history_pos = (int32_t)history_count;
            shell_prompt();
        }
        else if (c == '\b')
        {
            if (cmd_pos > 0)
            {
                cmd_pos--;
                console_putchar('\b');
                console_putchar(' ');
                console_putchar('\b');
            }
        }
        else if (c == KEY_ARROW_UP)
        {
            if (history_count == 0)
            {
                continue;
            }

            if (history_pos == (int32_t)history_count)
            {
                strncpy(temp_buffer, cmd_buffer, CMD_BUFFER_SIZE);
            }

            const int32_t oldest = (int32_t)(history_count > HISTORY_SIZE ? history_count - HISTORY_SIZE : 0);

            if (history_pos > oldest)
            {
                history_pos--;
                clear_line();
                const uint32_t idx = (uint32_t)history_pos % HISTORY_SIZE;
                strncpy(cmd_buffer, history[idx], CMD_BUFFER_SIZE);
                cmd_buffer[CMD_BUFFER_SIZE - 1] = '\0';
                cmd_pos = strlen(cmd_buffer);
                display_buffer();

                timer_wait(2);
            }
        }
        else if (c == KEY_ARROW_DOWN)
        {
            if (history_count == 0 || history_pos >= (int32_t)history_count)
            {
                continue;
            }

            history_pos++;
            clear_line();

            if (history_pos >= (int32_t)history_count)
            {
                strncpy(cmd_buffer, temp_buffer, CMD_BUFFER_SIZE);
                cmd_buffer[CMD_BUFFER_SIZE - 1] = '\0';
            }
            else
            {
                const uint32_t idx = (uint32_t)history_pos % HISTORY_SIZE;
                strncpy(cmd_buffer, history[idx], CMD_BUFFER_SIZE);
                cmd_buffer[CMD_BUFFER_SIZE - 1] = '\0';
            }

            cmd_pos = strlen(cmd_buffer);
            display_buffer();

            timer_wait(2);
        }
        else if (c == KEY_HOME)
        {
            clear_line();
            cmd_pos = 0;
        }
        else if (c == KEY_END)
        {
            clear_line();
            cmd_pos = strlen(cmd_buffer);
            display_buffer();
        }
        else if (c >= 0x20 && c < 0x7F && cmd_pos < CMD_BUFFER_SIZE - 1)
        {
            cmd_buffer[cmd_pos++] = c;
            console_putchar(c);
        }
    }
}
