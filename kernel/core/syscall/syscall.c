#include "syscall.h"
#include "syscall_table.h"
#include "sched/sched.h"

/**
 * @brief Helper to the syscall interrupt service routine
 * @param regs The registers
 */
static void syscall_isr(struct registers* regs)
{
    regs->eax = syscall_handler(regs);
}

void syscall_init(void)
{
    register_interrupt_handler(128, syscall_isr);
}

int32_t syscall_handler(struct registers* regs)
{
    if (!regs)
    {
        return -1;
    }

    const uint32_t number = regs->eax;

    if (number >= SYSCALL_ARRAY_SIZE(syscall_table))
    {
        return -1;
    }

    const struct syscall_entry* entry = &syscall_table[number];
    if (!entry->handler)
    {
        return -1;
    }

    struct syscall_context ctx =
    {
        .regs = regs,
        .number = number,
        .arg1 = regs->ebx,
        .arg2 = regs->ecx,
        .arg3 = regs->edx
    };

    return entry->handler(&ctx);
}
