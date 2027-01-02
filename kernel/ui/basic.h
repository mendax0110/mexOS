#ifndef KERNEL_BASIC_H
#define KERNEL_BASIC_H

#include "../../shared/types.h"

#define BASIC_MAX_VARS 26
#define BASIC_MAX_LINE_LEN 128
#define BASIC_MAX_PROGRAM_LINES 100
#define BASIC_STACK_SIZE 32
#define BASIC_MAX_ERROR_LEN 64

/**
 * @brief struct for BASIC interpreter for loop \struct basic_for_loop_t
 */
typedef struct basic_for_loop
{
    char var;
    int32_t limit;
    int32_t step;
    uint32_t line_index;
} basic_for_loop_t;

/**
 * @brief BASIC interpreter state structure \struct basic_state
 */
typedef struct basic_state
{
    int32_t variables[BASIC_MAX_VARS];
    char program[BASIC_MAX_PROGRAM_LINES][BASIC_MAX_LINE_LEN];
    uint32_t line_numbers[BASIC_MAX_PROGRAM_LINES];
    uint32_t line_count;
    uint32_t pc;
    int32_t stack[BASIC_STACK_SIZE];
    uint32_t stack_ptr;
    basic_for_loop_t for_stack[BASIC_STACK_SIZE];
    uint32_t for_stack_ptr;
    uint8_t running;
    uint8_t jump_pending;
    uint8_t jump_target;
    char error_msg[BASIC_MAX_ERROR_LEN];
} basic_state_t;

/**
 * @brief BASIC program structure \struct basic_file_t
 */
typedef struct basic_file
{
	char program[BASIC_MAX_PROGRAM_LINES][BASIC_MAX_LINE_LEN];
	uint32_t line_numbers[BASIC_MAX_PROGRAM_LINES];
	uint32_t line_count;
} basic_file_t;

/**
 * @brief Initialize BASIC interpreter
 */
void basic_init(void);

/**
 * @brief Execute a single BASIC line
 * @param line Line to execute
 * @return 0 on success, negative on error
 */
int32_t basic_execute_line(const char* line);

/**
 * @brief Load a BASIC program from a file
 * @param filename The name of the file to load
 * @return Pointer to a basic_file_t structure containing the loaded program, or NULL on error
 */
basic_file_t* basic_load_program(const char* filename);

/**
 * @brief Run stored BASIC program
 */
void basic_run_program(basic_file_t* program);

/**
 * @brief List stored program
 */
void basic_list_program(void);

/**
 * @brief Clear program memory
 */
void basic_clear_program(void);

/**
 * @brief Add line to program
 * @param line_num Line number
 * @param line Line content
 * @return 0 on success, negative on error
 */
int32_t basic_add_line(uint32_t line_num, const char* line);

/**
 * @brief Enter interactive BASIC mode
 */
void basic_interactive_mode(void);

/**
 * @brief Enter script mode to execute a BASIC program from a file
 * @param filename The name of the file containing the BASIC program
 */
void basic_script_mode(const char* filename);

/**
 * @brief Get a human-readable description for the last error
 * @return Pointer to a NUL-terminated error string
 */
const char* basic_get_error(void);

#endif
