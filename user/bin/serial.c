#include "runtime.h"

/**
 * @brief Main entry for the serial console user space binary
 * @return TODO AdrGos? shall be dispatched to thread instead of this? otherwise blocks scheduler?
 */
int main(void)
{
	user_println("Serial Test Program");
	user_println("Connect a serial terminal to COM1.");
	user_println("Press any key to continue...");

	user_serial_read_char();

	user_println("Sending test data...");

	const char* test_data = "Hello from mexOS!";

	for (const char* p = test_data; *p != '\0'; ++p)
	{
		user_serial_write_char(*p);
	}

	user_serial_write_char('\n');

	user_println("Waiting for serial input...");

	while (1)
	{
		unsigned char c;

		if (user_serial_try_read_char(&c) == 1)
		{
			user_putc((char)c);
		}

		yield();
	}

	return 0;
}