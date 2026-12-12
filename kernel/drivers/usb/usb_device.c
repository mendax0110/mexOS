#include "usb_device.h"
#include "lib/string.h"
#include "lib/log.h"

static struct usb_device devices[USB_MAX_DEVICES];
static bool device_used[USB_MAX_DEVICES];
static bool address_used[USB_MAX_DEVICES + 1];
static uint32_t device_count = 0;

int usb_device_allocate_address(uint8_t* address)
{
	if (!address)
	{
		return -1;
	}

	for (uint8_t addr = 1; addr <= USB_MAX_DEVICES; addr++)
	{
		if (!address_used[addr])
		{
			address_used[addr] = true;
			*address = addr;
			return 0;
		}
	}

	return -1;
}

void usb_device_release_address(const uint8_t address)
{
	if (address == 0 || address > USB_MAX_ADDRESS)
	{
		return;
	}

	address_used[address] = false;
}

bool usb_device_register(const struct usb_device* device)
{
	if (!device || device->address == 0 || device->address > USB_MAX_ADDRESS)
	{
		return false;
	}

	if (usb_device_find_by_address(device->address))
	{
		log_error_fmt("USB device register failed: address %u is already in use", device->address);
		return false;
	}

	if (usb_device_find_by_port(device->controller_index, device->port_index))
	{
		log_error_fmt("USB device register failed: controller %u port %u is already in use", device->controller_index, device->port_index);
		return false;
	}

	for (uint32_t dev = 0; dev < USB_MAX_DEVICES; dev++)
	{
		if (!device_used[dev])
		{
			devices[dev] = *device;
			device_used[dev] = true;
			address_used[device->address] = true;
			device_count++;

			log_info_fmt("Registered USB device: address=%u VID=%04X PID=%04X controller=%u port=%u",
				device->address, device->vendor_id, device->product_id,
				device->controller_index, device->port_index);
			return true;
		}
	}

	log_error_fmt("USB device register failed: no available slots for device on controller %u port %u", device->controller_index, device->port_index);
	return false;
}

bool usb_device_unregister(const uint32_t controller_index, const uint8_t port_index)
{
	for (uint32_t dev = 0; dev < USB_MAX_DEVICES; dev++)
	{
		if (!device_used[dev])
		{
			continue;
		}

		if (devices[dev].controller_index == controller_index && devices[dev].port_index == port_index)
		{

			const uint8_t address = devices[dev].address;
			memset(&devices[dev], 0, sizeof(devices[dev]));
			device_used[dev] = false;
			usb_device_release_address(address);

			if (device_count > 0)
			{
				device_count--;
			}

			log_info_fmt("Unregistering USB device: address=%u VID=%04X PID=%04X controller=%u port=%u",
				devices[dev].address, devices[dev].vendor_id, devices[dev].product_id,
				devices[dev].controller_index, devices[dev].port_index);

			return true;
		}
	}

	log_error_fmt("USB device unregister failed: no device found on controller %u port %u", controller_index, port_index);
	return false;
}

struct usb_device* usb_device_find_by_address(const uint8_t address)
{
	if (address == 0 || address > USB_MAX_ADDRESS)
	{
		return NULL;
	}

	for (uint32_t dev = 0; dev < USB_MAX_DEVICES; dev++)
	{
		if (device_used[dev] && devices[dev].address == address)
		{
			return &devices[dev];
		}
	}

	return NULL;
}

struct usb_device* usb_device_find_by_port(const uint32_t controller_index, const uint8_t port_index)
{
	for (uint32_t dev = 0; dev < USB_MAX_DEVICES; dev++)
	{
		if (device_used[dev] &&
			devices[dev].controller_index == controller_index &&
			devices[dev].port_index == port_index)
		{
			return &devices[dev];
		}
	}

	return NULL;
}

uint32_t usb_device_get_count(void)
{
	return device_count;
}