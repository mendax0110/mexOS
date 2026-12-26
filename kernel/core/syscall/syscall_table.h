#ifndef KERNEL_SYSCALL_TABLE_H
#define KERNEL_SYSCALL_TABLE_H

#include "../../../shared/types.h"
#include "../../../shared/syscall_numbers.h"
#include "syscall_impl.h"

/*
 * Designated initializers bind each handler directly to its ABI number.
 * The array length is inferred from the largest syscall constant used below;
 * unassigned indices remain NULL and are rejected by the dispatcher.
 */
static const struct syscall_entry syscall_table[] =
{
    [SYS_EXIT] = { .name = "exit", .handler = sys_exit, .argument_count = 1 },
    [SYS_WRITE] = { .name = "write", .handler = sys_write, .argument_count = 3 },
    [SYS_READ] = { .name = "read", .handler = sys_read, .argument_count = 3 },
    [SYS_YIELD] = { .name = "yield", .handler = sys_yield, .argument_count = 0 },
    [SYS_GETPID] = { .name = "getpid", .handler = sys_getpid, .argument_count = 0 },
    [SYS_FORK] = { .name = "fork", .handler = sys_fork, .argument_count = 0 },
    [SYS_WAIT] = { .name = "wait", .handler = sys_wait, .argument_count = 2 },
    [SYS_WAITPID] = { .name = "waitpid", .handler = sys_waitpid, .argument_count = 3 },
    [SYS_KILL] = { .name = "kill", .handler = sys_kill, .argument_count = 2 },
    [SYS_EXEC] = { .name = "exec", .handler = sys_exec, .argument_count = 3 },
    [SYS_SEND] = { .name = "send", .handler = sys_send, .argument_count = 3 },
    [SYS_RECV] = { .name = "recv", .handler = sys_recv, .argument_count = 3 },
    [SYS_PORT_CREATE] = { .name = "port_create", .handler = sys_port_create, .argument_count = 0 },
    [SYS_PORT_DESTROY] = { .name = "port_destroy", .handler = sys_port_destroy, .argument_count = 1 },
    [SYS_IOCTL] = { .name = "ioctl", .handler = sys_ioctl, .argument_count = 3 },
    [SYS_MMAP] = { .name = "mmap", .handler = sys_mmap, .argument_count = 1 },
    [SYS_MMAP_ANON] = { .name = "mmap_anon", .handler = sys_mmap_anon, .argument_count = 1 },
    [SYS_GETTIME] = { .name = "gettime", .handler = sys_gettime, .argument_count = 1 },
    [SYS_SETTIME] = { .name = "settime", .handler = sys_settime, .argument_count = 1 },
    [SYS_OPEN] = { .name = "open", .handler = sys_open, .argument_count = 2 },
    [SYS_CLOSE] = { .name = "close", .handler = sys_close, .argument_count = 1 },
    [SYS_READDIR] = { .name = "readdir", .handler = sys_readdir, .argument_count = 3 },
    [SYS_STAT] = { .name = "stat", .handler = sys_stat, .argument_count = 2 },
    [SYS_CHDIR] = { .name = "chdir", .handler = sys_chdir, .argument_count = 1 },
    [SYS_GETCWD] = { .name = "getcwd", .handler = sys_getcwd, .argument_count = 2 },
    [SYS_SHELL_EXEC] = { .name = "shell_exec", .handler = sys_shell_exec, .argument_count = 1 },
    [SYS_POLL_KEY] = { .name = "poll_key", .handler = sys_poll_key, .argument_count = 1 },
    [SYS_POLL_MOUSE] = { .name = "poll_mouse", .handler = sys_poll_mouse, .argument_count = 1 },
    [SYS_PTY_CREATE] = { .name = "pty_create", .handler = sys_pty_create, .argument_count = 0 },
    [SYS_PTY_ATTACH] = { .name = "pty_attach", .handler = sys_pty_attach, .argument_count = 1 },
    [SYS_PTY_READ] = { .name = "pty_read", .handler = sys_pty_read, .argument_count = 3 },
    [SYS_PTY_WRITE] = { .name = "pty_write", .handler = sys_pty_write, .argument_count = 3 },
    [SYS_PTY_DESTROY] = { .name = "pty_destroy", .handler = sys_pty_destroy, .argument_count = 1 },
    [SYS_DISPLAY_CLAIM] = { .name = "display_claim", .handler = sys_display_claim, .argument_count = 0 },
    [SYS_POWER] = { .name = "power", .handler = sys_power, .argument_count = 1 },
    [SYS_GETPROCS] = { .name = "getprocs", .handler = sys_getprocs, .argument_count = 2 },
    [SYS_GETUID] = { .name = "getuid", .handler = sys_getuid, .argument_count = 0 },
    [SYS_GETUSER] = { .name = "getuser", .handler = sys_getuser, .argument_count = 1 },
    [SYS_FS_MUTATE] = { .name = "fs_mutate", .handler = sys_fs_mutate, .argument_count = 2 },
    [SYS_UPTIME] = { .name = "uptime", .handler = sys_uptime, .argument_count = 0 },
    [SYS_SYSINFO] = { .name = "sysinfo", .handler = sys_sysinfo, .argument_count = 1 },
    [SYS_USB_INFO] = { .name = "usb_info", .handler = sys_usb_info, .argument_count = 1 },
    [SYS_USB_EDIT] = { .name = "usb_edit", .handler = sys_usb_edit, .argument_count = 3 },
    [SYS_NET_INFO] = { .name = "net_info", .handler = sys_net_info, .argument_count = 1 },
    [SYS_NET_CONFIG] = { .name = "net_config", .handler = sys_net_config, .argument_count = 1 },
    [SYS_NET_TRAFFIC] = { .name = "net_traffic", .handler = sys_net_traffic, .argument_count = 1 },
    [SYS_SHM_CREATE] = { .name = "shm_create", .handler = sys_shm_create, .argument_count = 1 },
    [SYS_SHM_MAP] = { .name = "shm_map", .handler = sys_shm_map, .argument_count = 1 },
    [SYS_SHM_DETACH] = { .name = "shm_detach", .handler = sys_shm_detach, .argument_count = 1 },
    [SYS_SHM_DESTROY] = { .name = "shm_destroy", .handler = sys_shm_destroy, .argument_count = 1 },
    [SYS_PIPE] = { .name = "pipe", .handler = sys_pipe, .argument_count = 1 },
    [SYS_DUP2] = { .name = "dup2", .handler = sys_dup2, .argument_count = 2 },
    [SYS_POLL_FD] = { .name = "poll_fd", .handler = sys_poll_fd, .argument_count = 2 },
    [SYS_SETPGID] = { .name = "setpgid", .handler = sys_setpgid, .argument_count = 2 },
    [SYS_GETPGID] = { .name = "getpgid", .handler = sys_getpgid, .argument_count = 1 },
    [SYS_MUNMAP] = { .name = "munmap", .handler = sys_munmap, .argument_count = 2 },
    [SYS_SERIAL_WRITE] = { .name = "serial_write", .handler = sys_serial_write, .argument_count = 1 },
    [SYS_SERIAL_READ] = { .name = "serial_read", .handler = sys_serial_read, .argument_count = 1 },
    [SYS_SERIAL_POLL] = { .name = "serial_poll", .handler = sys_serial_poll, .argument_count = 1 },
};

#endif // KERNEL_SYSCALL_TABLE_H