#ifndef SHARED_NET_ABI_H
#define SHARED_NET_ABI_H

#include "types.h"

/**
 * @brief Network interface status returned to user space. \struct network_info
 */
struct network_info
{
    uint32_t flags;
    uint8_t mac_address[6];
    uint16_t reserved;
    uint32_t ip_address;
    uint32_t subnet_mask;
    uint32_t gateway;
};

/**
 * @brief Network configuration update structure used for setting network parameters. \struct network_config_update
 */
struct network_config_update
{
    uint32_t fields;
    uint32_t ip_address;
    uint32_t subnet_mask;
    uint32_t gateway;
};

/**
 * @brief Network traffic statistics structure returned to user space. \struct network_traffic
 */
struct network_traffic
{
	uint32_t rx_bytes;
	uint32_t tx_bytes;
	uint32_t rx_packets;
	uint32_t tx_packets;
};

#define NETWORK_INFO_PRESENT (1u << 0)
#define NETWORK_CONFIG_SET_IP (1u << 0)
#define NETWORK_CONFIG_SET_SUBNET_MASK (1u << 1)
#define NETWORK_CONFIG_SET_GATEWAY (1u << 2)
#define NETWORK_CONFIG_SET_ALL (NETWORK_CONFIG_SET_IP | NETWORK_CONFIG_SET_SUBNET_MASK | NETWORK_CONFIG_SET_GATEWAY)

#endif // SHARED_NET_ABI_H