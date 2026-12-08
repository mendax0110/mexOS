#include "runtime.h"

/**
 * @brief Print an IPv4 address in dotted decimal format
 * @param address The IPv4 address to print
 */
static void print_ipv4(const uint32_t address)
{
    user_print_dec((int)((address >> 24) & 0xFF));
    user_putc('.');
    user_print_dec((int)((address >> 16) & 0xFF));
    user_putc('.');
    user_print_dec((int)((address >> 8) & 0xFF));
    user_putc('.');
    user_print_dec((int)(address & 0xFF));
}

/**
 * @brief Print a MAC address in colon-separated hexadecimal format
 * @param address The MAC address to print
 */
static void print_mac(const uint8_t address[6])
{
    static const char hex[] = "0123456789abcdef";

    for (uint32_t i = 0; i < 6; i++)
    {
        if (i != 0)
        {
            user_putc(':');
        }
        user_putc(hex[address[i] >> 4]);
        user_putc(hex[address[i] & 0x0F]);
    }
}

/**
 * @brief Parse an IPv4 address from a string in dotted decimal format
 * @param text The string containing the IPv4 address
 * @param address Pointer to a uint32_t to store the parsed address
 * @return 1 if parsing was successful, 0 otherwise
 */
static int parse_ipv4(const char* text, uint32_t* address)
{
    uint32_t result = 0;

    for (uint32_t octet_index = 0; octet_index < 4; octet_index++)
    {
        if (*text < '0' || *text > '9')
        {
            return 0;
        }

        uint32_t octet = 0;
        do
        {
            octet = octet * 10U + (uint32_t)(*text - '0');
            if (octet > 255U)
            {
                return 0;
            }
            text++;
        } while (*text >= '0' && *text <= '9');

        result = (result << 8) | octet;
        if (octet_index < 3)
        {
            if (*text != '.')
            {
                return 0;
            }
            text++;
        }
        else if (*text != '\0')
        {
            return 0;
        }
    }

    *address = result;
    return 1;
}

/**
 * @brief Set a specific network configuration field (IP, subnet mask, or gateway)
 * @param field The field to set ("ip", "subnet", or "gateway")
 * @param value The new value for the field in dotted decimal format
 * @return 0 on success, 1 on failure
 */
static int set_config(const char* field, const char* value)
{
    struct network_config_update update = { 0 };
    if (!parse_ipv4(value, &update.ip_address))
    {
        user_println("net: invalid IPv4 address");
        return 1;
    }

    if (user_streq(field, "ip"))
    {
        update.fields = NETWORK_CONFIG_SET_IP;
    }
    else if (user_streq(field, "subnet") || user_streq(field, "mask"))
    {
        update.fields = NETWORK_CONFIG_SET_SUBNET_MASK;
        update.subnet_mask = update.ip_address;
        update.ip_address = 0;
    }
    else if (user_streq(field, "gateway"))
    {
        update.fields = NETWORK_CONFIG_SET_GATEWAY;
        update.gateway = update.ip_address;
        update.ip_address = 0;
    }
    else
    {
        user_println("usage: net set {ip|subnet|gateway} ADDRESS");
        return 1;
    }

    if (net_set_config(&update) != 0)
    {
        user_println("net: update failed (admin permission, interface, or configuration required)");
        return 1;
    }

    user_println("Network configuration updated.");
    return 0;
}

/**
 * @brief Set all network configuration fields (IP, subnet mask, and gateway)
 * @param ip_text The new IP address in dotted decimal format
 * @param mask_text The new subnet mask in dotted decimal format
 * @param gateway_text The new gateway in dotted decimal format
 * @return 0 on success, 1 on failure
 */
static int set_all_config(const char* ip_text, const char* mask_text, const char* gateway_text)
{
    struct network_config_update update = { .fields = NETWORK_CONFIG_SET_ALL };
    if (!parse_ipv4(ip_text, &update.ip_address) ||
        !parse_ipv4(mask_text, &update.subnet_mask) ||
        !parse_ipv4(gateway_text, &update.gateway))
    {
        user_println("net: invalid IPv4 address");
        return 1;
    }

    if (net_set_config(&update) != 0)
    {
        user_println("net: update failed (admin permission, interface, or configuration required)");
        return 1;
    }

    user_println("Network configuration updated.");
    return 0;
}

static void record_network_traffic_stats(void)
{
	struct network_traffic stats = { 0 };
	if (net_get_traffic_stats(&stats) != 0)
	{
		user_println("net: failed to get traffic statistics");
		return;
	}

	user_print("Traffic statistics:\nPackets sent: ");
	user_print_dec(stats.tx_packets);
	user_print("\nPackets received: ");
	user_print_dec(stats.rx_packets);
	user_print("\nBytes sent: ");
	user_print_dec(stats.tx_bytes);
	user_print("\nBytes received: ");
	user_print_dec(stats.rx_bytes);
	user_putc('\n');
}

/**
 * @brief The main entry point of the net command.
 * @param argc The argument count.
 * @param argv The argument vector.
 * @return Exit status code.
 */
int main(const int argc, char** argv)
{
    if (argc == 5 && user_streq(argv[1], "set"))
    {
        return set_all_config(argv[2], argv[3], argv[4]);
    }

    if (argc == 4 && user_streq(argv[1], "set"))
    {
        return set_config(argv[2], argv[3]);
    }

	if (argc == 2 && user_streq(argv[1], "traffic"))
	{
		record_network_traffic_stats();
		return 0;
	}

    if (argc > 2 || (argc == 2 && !user_streq(argv[1], "status")))
    {
        user_println("usage: net [status] | net set IP MASK GATEWAY | net set {ip|subnet|gateway} ADDRESS");
        return 1;
    }

    struct network_info info;
    if (net_get_info(&info) != 0)
    {
        user_println("net: failed to query network status");
        return 1;
    }

    user_println("Network interface status");
    if (!(info.flags & NETWORK_INFO_PRESENT))
    {
        user_println("No network interface detected.");
        return 0;
    }

    user_print("MAC address: ");
    print_mac(info.mac_address);
    user_print("\nIPv4 address: ");
    print_ipv4(info.ip_address);
    user_print("\nSubnet mask: ");
    print_ipv4(info.subnet_mask);
    user_print("\nGateway: ");
    print_ipv4(info.gateway);
    user_putc('\n');
    return 0;
}