#include "runtime.h"
#include "../../shared/usb_abi.h"

/**
 * @brief Prints the status of a USB port on a controller
 * @param controller Pointer to the USB controller info
 * @param port The index of the USB port
 */
static void print_port_state(const struct usb_controller_info* controller, const uint32_t port)
{
    user_print("  Port ");
    user_print_dec((int)port);
    user_print(": ");

    if (controller->connected_ports & (1u << port))
    {
        user_print("connected");

        if (controller->enabled_ports & (1u << port))
        {
            user_println(", enabled");
        }
        else
        {
            user_println(", disabled");
        }

        return;
    }

    user_println("empty");
}

/**
 * @brief Prints information about a USB controller, including its type and the state of its ports
 * @param controller The USB controller information structure
 */
static void print_controller_info(const struct usb_controller_info* controller)
{
    user_print("Controller ");
    user_print_dec((int)controller->index);
    user_print(": ");

    switch (controller->type)
    {
        case USB_CONTROLLER_UHCI:
            user_println("UHCI");
            break;
        case USB_CONTROLLER_EHCI:
            user_println("EHCI");
            break;
        default:
            user_println("Unknown controller");
            return;
    }

    user_print("  Ports: ");
    user_print_dec((int)controller->port_count);
    user_print("\n");

    if (!(controller->flags & USB_CONTROLLER_PORT_STATUS_AVAILABLE))
    {
        user_println("  Port status: unavailable");
        return;
    }

    if (controller->port_count > 32)
    {
        user_println("  Invalid port count");
        return;
    }

    for (uint32_t port = 0; port < controller->port_count; port++)
    {
        print_port_state(controller, port);
    }
}

/**
 * @brief Prints information about the USB system
 * @param info The USB system information structure
 */
static void print_usb_info(const struct usb_system_info* info)
{
    user_println("USB host-controller status");
    user_println("--------------------------");

    user_print("Controllers detected: ");
    user_print_dec((int)info->controller_count);
    user_print("\n");

    user_print("Connected ports: ");
    user_print_dec((int)info->connected_port_count);
    user_print("\n");

    user_print("Enumerated devices: ");
    user_print_dec((int)info->enumerated_device_count);
    user_print("\n\n");

    for (uint32_t i = 0; i < info->controller_count; i++)
    {
        print_controller_info(&info->controllers[i]);
        user_print("\n");
    }

    if (info->enumerated_device_count == 0)
    {
        user_println("No USB devices have been enumerated.");
    }
}

/**
 * @brief Parses a non-negative integer
 * @param input The string to parse
 * @param value Destination for the parsed value
 * @return true on success, false otherwise
 */
static bool parse_number(const char* input, uint32_t* value)
{
    if (!input || !value || *input == '\0')
    {
        return false;
    }

    uint32_t result = 0;

    while (*input)
    {
        if (*input < '0' || *input > '9')
        {
            return false;
        }

        const uint32_t digit = (uint32_t)(*input - '0');

        if (result > (0xFFFFFFFFu - digit) / 10u)
        {
            return false;
        }

        result = result * 10u + digit;
        input++;
    }

    *value = result;
    return true;
}

/**
 * @brief Executes a USB controller port operation
 * @param operation The USB operation to perform
 * @param info Current USB system information
 * @param controller_index The selected controller index
 * @param port_index The selected port index
 * @return true on success, false otherwise
 */
static bool execute_usb_action(const uint32_t operation, const struct usb_system_info* info, const uint32_t controller_index, const uint32_t port_index)
{
    if (controller_index >= info->controller_count)
    {
        user_println("Invalid controller index.");
        return false;
    }

    const struct usb_controller_info* controller = &info->controllers[controller_index];
    if (port_index >= controller->port_count || port_index >= 32)
    {
        user_println("Invalid port index.");
        return false;
    }

    if (!(controller->connected_ports & (1u << port_index)))
    {
        user_println("No USB device connected to that port.");
        return false;
    }

    if (usb_do_edit(operation, controller_index, port_index) != 0)
    {
        user_println("USB operation failed.");
        return false;
    }

    user_println("USB operation completed successfully.");
    return true;
}

/**
 * @brief Prints the available USB commands
 */
static void print_usage(void)
{
    user_println("Usage:");
    user_println("  usbinfo");
    user_println("  usbinfo reset <controller> <port>");
    user_println("  usbinfo eject <controller> <port>");
}

/**
 * @brief Entry point for the usbinfo utility
 * @param argc The number of command-line arguments
 * @param argv The command-line arguments
 * @return Exit code
 */
int main(const int argc, char** argv)
{
    struct usb_system_info info;

    if (usb_get_info(&info) != 0)
    {
        user_println("usbinfo: failed to query USB status");
        return 1;
    }

    if (info.controller_count > USB_INFO_MAX_CONTROLLERS)
    {
        user_println("usbinfo: invalid controller information");
        return 1;
    }

    if (argc == 1)
    {
        print_usb_info(&info);

        if (info.controller_count == 0)
        {
            user_println("No supported USB host controllers detected.");
        }

        return 0;
    }

    if (argc != 4)
    {
        print_usage();
        return 1;
    }

    uint32_t controller_index;
    uint32_t port_index;

    if (!parse_number(argv[2], &controller_index) || !parse_number(argv[3], &port_index))
    {
        user_println("Invalid controller or port index.");
        print_usage();
        return 1;
    }

    uint32_t operation;

    if (user_streq(argv[1], "reset"))
    {
        operation = USB_EDIT_RESET;
        user_println("Reset USB port");
    }
    else if (user_streq(argv[1], "eject"))
    {
        operation = USB_EDIT_EJECT;
        user_println("Eject USB device");
    }
    else
    {
        user_println("Unknown USB operation.");
        print_usage();
        return 1;
    }

    if (!execute_usb_action(operation, &info, controller_index, port_index))
    {
        return 1;
    }

    if (usb_get_info(&info) != 0)
    {
        user_println("Failed to refresh the USB information.");
        return 1;
    }

    print_usb_info(&info);

    return 0;
}