#ifndef KERNEL_YUKON2_H
#define KERNEL_YUKON2_H

#include "network.h"

#define YUKON_VENDOR_ID 0x11AB
#define YUKON_DEVICE_ID 0x4352
#define YUKON_MMIO_SIZE 0x4000
#define YUKON_RX_COUNT 32
#define YUKON_RX_RING_COUNT 64
#define YUKON_TX_COUNT 64
#define YUKON_STATUS_COUNT 256
#define YUKON_FRAME_SIZE 2048

#define B0_CTST 0x0004
#define B0_IMSK 0x000C
#define B0_Y2_SP_ISRC2 0x001C
#define B0_Y2_SP_LISR 0x0028
#define B0_Y2_SP_ICR 0x002C
#define B2_MAC_1 0x0100
#define B2_E_0 0x011C
#define B2_TST_CTRL1 0x0158
#define B2_CHIP_ID 0x011B
#define B8_Q_REGS 0x0400
#define Y2_B8_PREF_REGS 0x0450
#define B16_RAM_REGS 0x0800
#define STAT_CTRL 0x0E80
#define STAT_LAST_IDX 0x0E84
#define STAT_LIST_ADDR_LO 0x0E88
#define STAT_LIST_ADDR_HI 0x0E8C
#define STAT_PUT_IDX 0x0E9C
#define STAT_FIFO_WM 0x0EAC
#define STAT_FIFO_ISR_WM 0x0EAD
#define STAT_LEV_TIMER_INI 0x0EB0
#define STAT_LEV_TIMER_CTRL 0x0EB8
#define STAT_TX_TIMER_INI 0x0EC0
#define STAT_TX_TIMER_CTRL 0x0EC8
#define STAT_ISR_TIMER_INI 0x0ED0
#define STAT_ISR_TIMER_CTRL 0x0ED8
#define BASE_GMAC_1 0x2800

#define Q_R1 0x0000
#define Q_XA1 0x0280
#define Q_CSR 0x34
#define Q_WM 0x40
#define PREF_UNIT_CTRL 0x00
#define PREF_UNIT_LAST_IDX 0x04
#define PREF_UNIT_ADDR_LO 0x08
#define PREF_UNIT_ADDR_HI 0x0C
#define PREF_UNIT_GET_IDX 0x10
#define PREF_UNIT_PUT_IDX 0x14

#define RB_START 0x00
#define RB_END 0x04
#define RB_WP 0x08
#define RB_RP 0x0C
#define RB_CTRL 0x28

#define RX_GMF_CTRL_T 0x0C48
#define RX_GMF_FL_MSK 0x0C4C
#define RX_GMF_FL_THR 0x0C50
#define RX_GMF_TR_THR 0x0C54
#define TX_GMF_CTRL_T 0x0D00
#define GMAC_CTRL 0x0F00
#define GPHY_CTRL 0x0F04
#define GMAC_IRQ_SRC 0x0F08
#define GMAC_IRQ_MSK 0x0F0C
#define GMAC_LINK_CTRL 0x0F10

#define GM_GP_CTRL 0x0004
#define GM_TX_CTRL 0x0008
#define GM_RX_CTRL 0x000C
#define GM_TX_FLOW_CTRL 0x0010
#define GM_SERIAL_MODE 0x0018
#define GM_SRC_ADDR_1L 0x001C
#define GM_SRC_ADDR_2L 0x0028
#define GM_SMI_CTRL 0x0080
#define GM_SMI_DATA 0x0084
#define GM_PHY_ADDR 0x0088
#define GM_MC_ADDR_H1 0x0034
#define GM_MIB_CNT_BASE 0x0100
#define GM_MIB_CNT_END 0x025C
#define GM_RXF_UC_OK (GM_MIB_CNT_BASE + 0)
#define GM_TXF_UC_OK (GM_MIB_CNT_BASE + 4)
#define GM_RXF_BC_OK (GM_MIB_CNT_BASE + 8)
#define GM_RXE_FIFO_OV (GM_MIB_CNT_BASE + 176)

#define CS_RST_CLR (1u << 1)
#define CS_MRST_CLR (1u << 3)
#define TST_CFG_WRITE_ON (1u << 1)
#define TST_CFG_WRITE_OFF (1u << 0)
#define GPC_RST_CLR (1u << 1)
#define GPC_RST_SET (1u << 0)
#define GMC_RST_CLR (1u << 1)
#define GMC_RST_SET (1u << 1)
#define GMLC_RST_CLR (1u << 1)
#define GMLC_RST_SET (1u << 0)
#define GM_GPCR_TX_ENA (1u << 12)
#define GM_GPCR_RX_ENA (1u << 11)
#define GM_GPCR_DUP_FULL (1u << 5)
#define GM_GPCR_SPEED_100 (1u << 3)
#define GM_GPCR_PROM_ENA (1u << 14)
#define GM_GPCR_SPEED_1000 (1u << 6)
#define GM_RXCR_UCF_ENA (1u << 15)
#define GM_RXCR_MCF_ENA (1u << 14)
#define GM_RXCR_CRC_DIS (1u << 13)
#define GM_SMOD_VLAN_ENA (1u << 12)
#define GM_SMOD_GMII_MODE (1u << 2)
#define GMF_OPER_ON (1u << 3)
#define GMF_RX_F_FL_ON (1u << 7)
#define GMF_RST_CLR (1u << 1)
#define SC_STAT_CLR_IRQ (1u << 4)
#define SC_STAT_OP_ON (1u << 3)
//#define SC_STAT_RST_CLR (1u << 1)
#define SC_STAT_RST_CLR (1u << 0)
#define SC_STAT_RST_SET (1u << 1)
#define TIM_START (1u << 2)
#define BMU_CLR_IRQ_CHK (1u << 10)
#define BMU_START (1u << 8)
#define BMU_FIFO_OP_ON (1u << 7)
#define BMU_FIFO_ENA (1u << 5)
#define BMU_FIFO_RST (1u << 4)
#define BMU_OP_OFF (1u << 2)
#define BMU_OP_ON (1u << 3)
#define BMU_RST_CLR (1u << 1)
#define BMU_CLR_RESET (BMU_FIFO_RST | BMU_OP_OFF | BMU_RST_CLR)
#define PREF_UNIT_OP_ON (1u << 3)
#define PREF_UNIT_RST_CLR (1u << 1)
#define PREF_UNIT_RST_SET (1u << 0)
#define RB_RST_CLR (1u << 1)
#define RB_ENA_OP_MD (1u << 3)
#define RB_ENA_STFWD (1u << 5)
#define HW_OWNER (1u << 7)
#define OP_ADDR64 0x21
#define OP_PACKET 0x41
#define OP_RXADDR 0x64
#define OP_RXSTAT 0x60
#define OP_TXINDEXLE 0x68
#define Y2_IS_STAT_BMU (1u << 30)
#define Y2_IS_IRQ_PHY1 (1u << 4)
#define Y2_IS_IRQ_MAC1 (1u << 3)
#define Y2_IS_CHK_RX1 (1u << 2)
#define Y2_IS_CHK_TXA1 (1u << 0)
#define Y2_IS_BASE ((1u << 31) | Y2_IS_STAT_BMU)
#define Y2_IS_PORT_1 (Y2_IS_IRQ_PHY1 | Y2_IS_IRQ_MAC1 | Y2_IS_CHK_TXA1 | Y2_IS_CHK_RX1)
#define GM_SMI_CT_REG_A_MSK (0x1Fu << 6)
#define GM_SMI_CT_OP_RD (1u << 5)
#define GM_SMI_CT_RD_VAL (1u << 4)
#define GM_SMI_CT_BUSY (1u << 3)
#define GM_PAR_MIB_CLR (1u << 5)
#define PHY_MARV_PHY_STAT 0x11
#define GMR_FS_JABBER (1u << 12)
#define GMR_FS_UN_SIZE (1u << 11)
#define GMR_FS_BAD_FC (1u << 6)
#define GMR_FS_MII_ERR (1u << 5)
#define GMR_FS_LONG_ERR (1u << 4)
#define GMR_FS_FRAGMENT (1u << 3)
#define GMR_FS_CRC_ERR (1u << 1)
#define GMR_FS_RX_FF_OV (1u << 0)
#define GMR_FS_ANY_ERR (GMR_FS_JABBER | GMR_FS_UN_SIZE | GMR_FS_BAD_FC | \
                        GMR_FS_MII_ERR | GMR_FS_LONG_ERR | GMR_FS_FRAGMENT | \
                        GMR_FS_CRC_ERR | GMR_FS_RX_FF_OV)
#define PHY_CTRL 0x00
#define PHY_AN_ADV 0x04
#define PHY_CTRL_ANE (1u << 12)
#define PHY_CTRL_RE_CFG (1u << 9)
#define PHY_AN_10_HALF (1u << 5)
#define PHY_AN_10_FULL (1u << 6)
#define PHY_AN_100_HALF (1u << 7)
#define PHY_AN_100_FULL (1u << 8)
#define PHY_AN_CSMA 1u
#define RX_TRUNC_ON (1u << 27)
#define PHY_STAT_LINK (1u << 10)
#define PHY_STAT_RESOLVED (1u << 11)

/**
 * @brief Yukon LE (List Element) structure for RX/TX descriptors. \struct yukon_le_t
 */
typedef struct yukon_le
{
	uint32_t address;
	uint16_t length;
	uint8_t control;
	volatile uint8_t opcode;
} PACKED yukon_le_t;

/**
 * @brief Yukon Status LE (List Element) structure for status descriptors. \struct yukon_status_le_t
 */
typedef struct yukon_status_le
{
	uint32_t status;
	uint16_t length;
	uint8_t css;
	volatile uint8_t opcode;
} PACKED yukon_status_le_t;

/**
 * @brief Yukon-II device structure for tracking state and resources. \struct yukon2_device_t
 */
typedef struct yukon2_device
{
	volatile uint8_t* mmio;
	uint8_t irq_line;
	uint8_t mac[6];
	yukon_le_t* rx_ring;
	uint32_t rx_ring_phys;
	uint8_t* rx_buffers[YUKON_RX_COUNT];
	uint32_t rx_buffer_phys[YUKON_RX_COUNT];
	yukon_le_t* tx_ring;
	uint32_t tx_ring_phys;
	uint8_t* tx_buffers[YUKON_TX_COUNT];
	uint32_t tx_buffer_phys[YUKON_TX_COUNT];
	yukon_status_le_t* status_ring;
	uint32_t status_ring_phys;
	uint16_t rx_consumer;
	uint16_t rx_producer;
	uint16_t tx_consumer;
	uint16_t tx_producer;
	uint16_t status_consumer;
	network_debug_status_t debug;
	bool present;
} yukon2_device_t;

/**
 * @brief Initialize the Yukon-II network interface.
 * @return true if successful, false otherwise
 */
bool yukon2_init(void);

/**
 * @brief Check if the Yukon-II network interface is present.
 * @return true if present, false otherwise
 */
bool yukon2_is_present(void);

/**
 * @brief Retrieve the MAC address of the Yukon-II network interface.
 * @param out_mac Pointer to a buffer to store the MAC address (6 bytes)
 * @return true if successful, false otherwise
 */
bool yukon2_get_mac_address(uint8_t* out_mac);

/**
 * @brief Send a network frame using the Yukon-II network interface.
 * @param data Pointer to the data to send
 * @param length Length of the data in bytes
 * @return true if successful, false otherwise
 */
bool yukon2_send(const uint8_t* data, size_t length);

/**
 * @brief Poll the Yukon-II network interface for received frames and status updates.
 */
void yukon2_poll(void);

/**
 * @brief Retrieve debug status information from the Yukon-II network interface.
 * @param out_status Pointer to a structure to store the debug status
 * @return true if successful, false otherwise
 */
bool yukon2_get_debug_status(network_debug_status_t* out_status);

/**
 * @brief Retrieve network traffic statistics from the Yukon-II network interface.
 * @param out_traffic Pointer to a structure to store the traffic statistics
 */
void yukon2_get_traffic_stats(network_traffic_internal_t* out_traffic);

/**
 * @brief Helper to access phyread in shell NOTE AdrGos: Decide if i really wanna keep this!
 * @param reg The register
 * @param out_value The out val
 * @return true if successful, false otherwise
 */
bool yukon2_phy_read(uint8_t reg, uint16_t* out_value);

/**
 * @brief Helper to access phywrite in shell NOTE AdrGos: Decide if i really wanna keep this!
 * @param reg The register
 * @param value The out val
 * @return true if successful, false otherwise
 */
bool yukon2_phy_write(uint8_t reg, uint16_t value);

#endif
