#ifndef KERNEL_SYSCALL_H
#define KERNEL_SYSCALL_H

#include "../../../shared/types.h"
#include "arch/i686/idt.h"

/**
 * @brief Helper to determine the size of the syscall entry
 * @param array The array to pass
 */
#define SYSCALL_ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))

/**
 * @brief Struct representing the syscall context \struct syscall_context
 */
struct syscall_context
{
	struct registers* regs;
	uint32_t number;
	uint32_t arg1;
	uint32_t arg2;
	uint32_t arg3;
};

/**
 * @brief Typdef for the callback
 */
typedef int32_t (*syscall_handler_t)(struct syscall_context* ctx);

/**
 * @brief Struct representing the syscall entry \struct syscall_entry
 */
struct syscall_entry
{
	const char* name;
	syscall_handler_t handler;
	uint8_t argument_count;
};

/**
 * @brief Initialize the syscall handler
 */
void syscall_init(void);

/**
 * @brief Dispatch a userspace system call.
 * @param regs Mutable interrupt frame. SYS_EXEC updates its saved user state.
 * @return The syscall result, or -1 for an unknown/unimplemented syscall.
 */
int syscall_handler(struct registers* regs);

#endif
