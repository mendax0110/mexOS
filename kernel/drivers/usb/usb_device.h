#ifndef KERNEL_USB_DEVICE_H
#define KERNEL_USB_DEVICE_H

#include "../../../shared/types.h"

/**
 * @brief Maximum number of USB devices supported by the system
 */
#define USB_MAX_DEVICES 127

/**
 * @brief Maximum USB address value (0-127)
 */
#define USB_MAX_ADDRESS 127

/**
 * @brief Represents a USB device connected to the system. \struct usb_device
 */
struct usb_device
{
	uint8_t address;
	uint8_t endpoint0_max_packet_size;
	bool low_speed;
	uint32_t controller_index;
	uint8_t port_index;
	uint16_t vendor_id;
	uint16_t product_id;
	uint8_t device_class;
	uint8_t device_subclass;
	uint8_t device_protocol;
	uint8_t bulk_in_endpoint;
	uint8_t bulk_out_endpoint;
	uint8_t bulk_in_max_packet_size;
	uint8_t bulk_out_max_packet_size;
	uint8_t bulk_in_toggle;
	uint8_t bulk_out_toggle;
};

/**
 * @brief Registers a USB device with the system
 * @param device Pointer to the USB device structure
 * @return true on success, false on failure
 */
bool usb_device_register(const struct usb_device* device);

/**
 * @brief Unregisters a USB device from the system
 * @param controller_index The index of the USB controller
 * @param port_index The index of the USB port
 * @return true on success, false on failure
 */
bool usb_device_unregister(uint32_t controller_index, uint8_t port_index);

/**
 * @brief Finds a USB device by its address
 * @param address The USB address of the device
 * @return Pointer to the USB device structure, or NULL if not found
 */
struct usb_device* usb_device_find_by_address(uint8_t address);

/**
 * @brief Finds a USB device by its controller and port index
 * @param controller_index The index of the USB controller
 * @param port_index The index of the USB port
 * @return Pointer to the USB device structure, or NULL if not found
 */
struct usb_device* usb_device_find_by_port(uint32_t controller_index, uint8_t port_index);

/**
 * @brief Gets the count of registered USB devices
 * @return The number of registered USB devices
 */
uint32_t usb_device_get_count(void);

/**
 * @brief Allocates a new USB address for a device
 * @param address Pointer to store the allocated USB address
 * @return 0 on success, -1 on failure
 */
int usb_device_allocate_address(uint8_t* address);

/**
 * @brief Releases a previously allocated USB address
 * @param address The USB address to release
 */
void usb_device_release_address(uint8_t address);

#endif