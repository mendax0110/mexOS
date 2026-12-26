#include "kernel.h"
#include "diag/panic.h"
#include "exec/elf.h"
#include "include/config.h"
#include "arch/i686/gdt.h"
#include "arch/i686/idt.h"
#include "arch/i686/arch.h"
#include "arch/i686/boot_helper.h"
#include "mm/pmm.h"
#include "mm/heap.h"
#include "mm/vmm.h"
#include "sched/sched.h"
#include "ipc/ipc.h"
#include "ui/console.h"
#include "sched/timer.h"
#include "core/initrd.h"
#include "core/syscall/syscall.h"
#include "drivers/input/keyboard.h"
#include "core/userland.h"
#include "lib/log.h"
#include "ui/vterm.h"
#include "drivers/storage/ata.h"
#include "drivers/storage/ahci.h"
#include "drivers/char/rtc.h"
#include "drivers/bus/acpi.h"
#include "drivers/bus/pci.h"
#include "drivers/video/vesa.h"
#include "fs/fs.h"
#include "../tests/sched/test_task.h"
#include "include/addr.h"
#include "include/assert.h"
#include "core/rollback.h"
#include "drivers/input/mouse.h"
#include "mm/alloc_track.h"
#include "perm/perm.h"
#include "core/pty.h"
#include "core/shm.h"
#include "drivers/network/network.h"
#include "drivers/network/net_stack.h"
#include "drivers/usb/usb.h"
#if CONFIG_KERNEL_SHELL
#include "apps/shell.h"
#endif

extern uint32_t kernel_virtual_start;
extern uint32_t _kernel_end;
static uint8_t kernel_heap_mem[KERNEL_HEAP_SIZE] ALIGNED(4096);

static kernel_user_map g_user_map;
static kernel_user_id root_user = { .username = "root", .password = "password", .uid = 0, .type = 0 };
static kernel_user_id alice_user = { .username = "adrian", .password = "password", .uid = 1000, .type = 0 };
static kernel_group_id root_group = { .name = "root", .gid = 0 };
static kernel_group_id alice_group = { .name = "adrian", .gid = 100 };
static bool desktop_mode_requested = false;
static bool kernel_console_requested = false;


NORETURN static void idle_task(void)
{
    while (1)
    {
        sched_reap_zombies();
        hlt();
    }
}

NORETURN static void init_task(void)
{
    console_write("[init] Init task started\n");
    console_write("[init] mexOS microkernel v0.1\n");
    console_write("[init] IPC and scheduling ready\n");

#if CONFIG_KERNEL_SHELL
    if (kernel_console_requested)
    {
        console_write("[init] Starting kernel recovery console\n");
        shell_run();
    }
#endif

    if (userland_spawn_init(VTERM_CONSOLE, desktop_mode_requested))
    {
        const struct task* current = sched_get_current();
        if (current)
        {
            task_exit(current->id, 0);
        }
        schedule();

        while (1)
        {
            hlt();
        }
    }

    PANIC_FMT("Failed to spawn init process on terminal %u", VTERM_CONSOLE);
}

NORETURN static void selftest_task(void)
{
    test_task();
    while (1)
    {
        hlt();
    }
}

void kernel_main(const uint32_t mboot_magic, const uint32_t mboot_info)
{
    console_init();
    desktop_mode_requested =
        mboot_magic == 0x2BADB002 &&
        boot_has_option(mboot_info, "desktop") &&
        !boot_has_option(mboot_info, "console");
    kernel_console_requested =
        mboot_magic == 0x2BADB002 &&
        boot_has_option(mboot_info, "kernel-console");

    console_write("mexOS Microkernel\n");
    console_write("=================\n\n");
    if (kernel_console_requested)
    {
        console_write("[boot] Requested session: kernel recovery console\n");
    }
    else
    {
        console_write(desktop_mode_requested
            ? "[boot] Requested session: desktop\n"
            : "[boot] Requested session: user console\n");
    }

    log_init();
    log_info("Boot sequence started");

    TRY_CTX("boot_core", NULL)
    {
        console_write("[boot] Loading kernel symbol table...\n");
        elf_init_symbols(mboot_info);

        ASSERT(mboot_magic == 0x2BADB002);

        console_write("[boot] Initializing GDT...\n");
        gdt_init();

        console_write("[boot] Initializing IDT...\n");
        idt_init();
    }

    TRY_CTX("memory_subsystem", LAMBDA(void, (void), {
        heap_shutdown();
        vmm_shutdown();
        pmm_shutdown();
        log_warn("Rolling back memory initialization");
    }))
    {
        console_write("[boot] Initializing memory...\n");

        const uint32_t mem_end = KERNEL_DIRECT_MAP_MB * 1024 * 1024;
        pmm_init(mem_end, PTR_TO_U32(&_kernel_end));
        pmm_init_region(0x100000, mem_end - 0x100000);
        log_warn_fmt("Physical Memory Manager initialized with %u bytes of memory", mem_end);

        const uint32_t kernel_size = (PTR_TO_U32(&_kernel_end) - PTR_TO_U32(&kernel_virtual_start) + 0xFFF) & ~0xFFF;
        const uint32_t bitmap_size = (mem_end / PMM_BLOCK_SIZE / PMM_BLOCKS_PER_BYTE + 0xFFF) & ~0xFFF;
        const uint32_t total_reserved = kernel_size + bitmap_size;

        log_warn_fmt("Kernel size: %u bytes, reserving memory region 0x100000 - 0x%x", total_reserved, 0x100000 + total_reserved);
        pmm_deinit_region(0x100000, total_reserved);

        elf_reserve_grub_sections(mboot_info);

        alloc_track_init();

        const void* heap_start = heap_init(PTR_TO_U32(kernel_heap_mem), KERNEL_HEAP_SIZE);
        log_warn_fmt("Kernel heap initialized at %p with size %u bytes", heap_start, KERNEL_HEAP_SIZE);
        ASSERT(heap_start != NULL);

        vmm_init();

        console_write("[boot] Initializing double-fault handler...\n");
        df_tss_init();
    }

    TRY_CTX("core_services", NULL)
    {
        console_write("[boot] Initializing IPC...\n");
        ipc_init();
        pty_init();
        shm_init();

        console_write("[boot] Initializing scheduler...\n");
        sched_init();

        console_write("[boot] Initializing syscalls...\n");
        syscall_init();
    }

    TRY_CTX("hardware", LAMBDA(void, (void), {
        keyboard_shutdown();
        log_warn("Rolling back hardware initialization");
    }))
    {
        console_write("[boot] Initializing framebuffer...\n");
        vesa_init(PTR_FROM_U32(mboot_info));
        if (desktop_mode_requested && !vesa_is_available())
        {
            console_write("[boot] No usable framebuffer; falling back to console\n");
            desktop_mode_requested = false;
        }

        console_write("[boot] Initializing PCI bus...\n");
        pci_init();

        MEMO("cehck this: 192.168.178.50/24, gw 192.168.178.1")
        console_write("[boot] Initializing network...\n");
        if (network_init())
        {
            struct net_stack_config config = net_stack_get_config();
            uint32_t ip_addr, subnet_mask, gateway;
            if (net_aton("192.168.178.50", &ip_addr) &&
                net_aton("255.255.255.0", &subnet_mask) &&
                net_aton("192.168.178.1", &gateway))
            {
                config.ip_address = ip_addr;
                config.subnet_mask = subnet_mask;
                config.gateway = gateway;
                net_stack_set_ip_config(config.ip_address, config.subnet_mask, config.gateway);
            }
        }
        else
        {
            log_warn("Network initialization failed; continuing without network support");
        }

        console_write("[boot] Initializing USB controllers...\n");
        usb_init();

        console_write("[boot] Initializing ACPI...\n");
        acpi_init();

        console_write("[boot] Initializing RTC...\n");
        rtc_init();

        console_write("[boot] Initializing keyboard...\n");
        keyboard_init();

        console_write("[boot] Initializing mouse...\n");
        mouse_init();
    }

    TRY_CTX("storage", LAMBDA(void, (void), {
        log_save("/var/log/kernel.log");
        fs_sync();
        ahci_shutdown();
        ata_shutdown();
        log_warn("Rolling back storage initialization");
    }))
    {
        console_write("[boot] Initializing ATA disk driver...\n");
        ata_init();

        console_write("[boot] Initializing AHCI SATA driver...\n");
        ahci_init();

        console_write("[boot] Initializing filesystem...\n");
        fs_init();

        console_write("[boot] Checking for installed mexOS storage...\n");
        mount_installed_disk();

        if (CONFIG_BOOT_DISK_INSTALLER)
        {
            if (!fs_is_disk_enabled())
            {
                console_write("[boot] Scanning for storage drives...\n");
                scan_drives();
            }
        }
        if (!fs_is_disk_enabled())
        {
            console_write("[boot] Continuing with RAM filesystem\n");
        }

        console_write("[boot] Installing initrd user programs...\n");
        MEMO("update kconfig to properly handle this")
        if (CONFIG_INITRD)
        {
            if (initrd_install() != 0)
            {
                log_warn("Failed to install initrd user programs");
            }
        }
    }

    TRY_CTX("user_management", LAMBDA(void, (void), {
        log_warn("Rolling back user management initialization");
    }))
    {
        console_write("[boot] Initializing user management...\n");

        create_user_map(&g_user_map);

        user_map_add_user(&g_user_map, &root_user);
        user_map_add_user(&g_user_map, &alice_user);

        user_map_add_group(&g_user_map, &root_group);
        user_map_add_group(&g_user_map, &alice_group);

        perm_grant(&root_user, KERNEL_PERM_READ | KERNEL_PERM_WRITE |
                                        KERNEL_PERM_EXEC | KERNEL_PERM_ADMIN);

        perm_grant(&alice_user, KERNEL_PERM_READ | KERNEL_PERM_WRITE);

        perm_set_active_map(&g_user_map);

        if (CONFIG_INITRD)
        {
            set_user_id(&alice_user);
            set_group_id(&alice_group);
        }
        else
        {
            set_user_id(&root_user);
            set_group_id(&root_group);
        }

        console_write("[boot] Logged in as: ");
        console_write(root_user.username);
        console_write("\n");
    }

    TRY_CTX("runtime", LAMBDA(void, (void), {
        timer_disable();
        log_warn("Rolling back runtime initialization");
    }))
    {
        console_write("[boot] Initializing timer...\n");
        timer_init(TICK_FREQUENCY_HZ);

        console_write("[boot] Creating tasks...\n");

        const struct task* idle = task_create(idle_task, TASK_PRIORITY_HIGH, true);
        vterm_set_owner(VTERM_CONSOLE, idle->pid);

        struct task* init = task_create(init_task, TASK_PRIORITY_NORMAL, true);
        init->uid = CONFIG_INITRD ? alice_user.uid : root_user.uid;
        init->gid = CONFIG_INITRD ? alice_group.gid : root_group.gid;
        vterm_set_owner(VTERM_CONSOLE, init->pid);

        MEMO("check why this does not exec")
        if (CONFIG_RUN_SELFTESTS)
        {
            const struct task* test = task_create(selftest_task, TASK_PRIORITY_HIGH, true);
            vterm_set_owner(VTERM_USER1, test->pid);
        }
    }

    console_write("[boot] Boot complete!\n\n");
    log_info("Boot sequence complete");

    sti();
    schedule();

    PANIC_FMT("Scheduler returned to kernel_main, this should not happen");
}
