#include "yukon2.h"

#include "arch/i686/arch.h"
#include "arch/i686/idt.h"
#include "drivers/bus/pci.h"
#include "drivers/network/net_stack.h"
#include "lib/log.h"
#include "lib/string.h"
#include "mm/pmm.h"
#include "mm/vmm.h"


static yukon2_device_t g_yukon;
static uint8_t g_phy_addr = 0;

/**
 * @brief Read an 8-bit value from the specified register of the Yukon-II device.
 * @param reg The register offset to read from.
 * @return The 8-bit value read from the register.
 */
static uint8_t read8(const uint16_t reg)
{
    return g_yukon.mmio[reg];
}

/**
 * @brief Read an 16-bit value from the specified register of the Yukon-II device.
 * @param reg The register offset to read from.
 * @return The 16-bit value read from the register.
 */
static uint16_t read16(const uint16_t reg)
{
    return *(volatile uint16_t*)(g_yukon.mmio + reg);
}

/**
 * @brief Read a 32-bit value from the specified register of the Yukon-II device.
 * @param reg The register offset to read from.
 * @return The 32-bit value read from the register.
 */
static uint32_t read32(const uint16_t reg)
{
    return *(volatile uint32_t*)(g_yukon.mmio + reg);
}

/**
 * @brief Write an 8-bit value to the specified register of the Yukon-II device.
 * @param reg The register offset to write to.
 * @param value The 8-bit value to write to the register.
 */
static void write8(const uint16_t reg, const uint8_t value)
{
    g_yukon.mmio[reg] = value;
}

/**
 * @brief Write a 16-bit value to the specified register of the Yukon-II device.
 * @param reg The register offset to write to.
 * @param value The 16-bit value to write to the register.
 */
static void write16(const uint16_t reg, const uint16_t value)
{
    *(volatile uint16_t*)(g_yukon.mmio + reg) = value;
}

/**
 * @brief Write a 32-bit value to the specified register of the Yukon-II device.
 * @param reg The register offset to write to.
 * @param value The 32-bit value to write to the register.
 */
static void write32(const uint16_t reg, const uint32_t value)
{
    *(volatile uint32_t*)(g_yukon.mmio + reg) = value;
}


static void write_gmac16(const uint16_t reg, const uint16_t value)
{
    write16(BASE_GMAC_1 + reg, value);
}

/**
 * @brief Write a MAC address to the specified register of the Yukon-II device.
 * @param reg The register offset to write to.
 * @param address The MAC address to write.
 */
static void write_gmac_address(const uint16_t reg, const uint8_t address[6])
{
    write_gmac16(reg, (uint16_t)(address[0] | ((uint16_t)address[1] << 8)));
    write_gmac16(reg + 4, (uint16_t)(address[2] | ((uint16_t)address[3] << 8)));
    write_gmac16(reg + 8, (uint16_t)(address[4] | ((uint16_t)address[5] << 8)));
}

/**
 * @brief Allocate a page of memory suitable for DMA operations and return its physical address.
 * @param out_phys The pointer to store the physical address of the allocated page.
 * @return A pointer to the allocated page in virtual memory, or NULL if allocation fails.
 */
static void* alloc_dma_page(uint32_t* out_phys)
{
    void* page = pmm_alloc_block();
    if (!page)
    {
        return NULL;
    }

    *out_phys = (uintptr_t)page;
    page = phys_to_virt(*out_phys);
    memset(page, 0, PMM_BLOCK_SIZE);
    return page;
}

/**
 * @brief Wait for the SMI (Serial Management Interface) to become idle.
 * @return true if the SMI is idle, false if a timeout occurred.
 */
static bool wait_smi_idle(void)
{
    uint32_t timeout = 100000;
    while ((read16(BASE_GMAC_1 + GM_SMI_CTRL) & GM_SMI_CT_BUSY) && --timeout)
    {
        io_wait();
    }
    return timeout != 0;
}

/**
 * @brief Write a value to the specified PHY register.
 * @param reg The PHY register offset to write to.
 * @param value The value to write to the PHY register.
 * @return true if the write was successful, false otherwise.
 */
static bool phy_write(const uint8_t reg, const uint16_t value)
{
    if (!wait_smi_idle())
    {
        return false;
    }

    write_gmac16(GM_SMI_DATA, value);
    //write_gmac16(GM_SMI_CTRL, (uint16_t)(((uint16_t)reg << 6) & GM_SMI_CT_REG_A_MSK) | GM_SMI_CT_BUSY);
    write_gmac16(GM_SMI_CTRL,
		(uint16_t)(((uint16_t)g_phy_addr << 11) |
			(((uint16_t)reg << 6) & GM_SMI_CT_REG_A_MSK) |
			GM_SMI_CT_BUSY));
	return wait_smi_idle();
}

/**
 * @brief Read a value from the specified PHY register.
 * @param reg The PHY register offset to read from.
 * @param out_value The pointer to store the value read from the PHY register.
 * @return true if the read was successful, false otherwise.
 */
static bool phy_read(const uint8_t reg, uint16_t* out_value)
{
    if (!out_value || !wait_smi_idle())
    {
        return false;
    }

    //write_gmac16(GM_SMI_CTRL, (uint16_t)((((uint16_t)reg << 6) & GM_SMI_CT_REG_A_MSK) | GM_SMI_CT_OP_RD));
	write_gmac16(GM_SMI_CTRL,
				(uint16_t)(((uint16_t)g_phy_addr << 11) |
					(((uint16_t)reg << 6) & GM_SMI_CT_REG_A_MSK) |
					GM_SMI_CT_OP_RD));

    uint32_t timeout = 100000;
    do
    {
        if (read16(BASE_GMAC_1 + GM_SMI_CTRL) & GM_SMI_CT_RD_VAL)
        {
            *out_value = read16(BASE_GMAC_1 + GM_SMI_DATA);
            return true;
        }
        io_wait();
    } while (--timeout);

    return false;
}

/**
 * @brief Clear the MIB counters.
 */
static void clear_mib_counters(void)
{
    const uint16_t phy_address = read16(BASE_GMAC_1 + GM_PHY_ADDR);
    write_gmac16(GM_PHY_ADDR, (uint16_t)(phy_address | GM_PAR_MIB_CLR));
    for (uint16_t reg = GM_MIB_CNT_BASE; reg <= GM_MIB_CNT_END; reg += 4)
    {
        (void)read16((uint16_t)(BASE_GMAC_1 + reg));
    }
    write_gmac16(GM_PHY_ADDR, phy_address);
}

/**
 * @brief Initialize the prefetch unit for the specified queue.
 * @param queue The queue number.
 * @param ring_phys The physical address of the ring buffer.
 * @param last_index The index of the last descriptor in the ring.
 */
static void prefetch_init(const uint16_t queue, const uint32_t ring_phys, const uint16_t last_index)
{
    const uint16_t base = (uint16_t)(Y2_B8_PREF_REGS + queue);
    write32(base + PREF_UNIT_CTRL, PREF_UNIT_RST_SET);
    write32(base + PREF_UNIT_CTRL, PREF_UNIT_RST_CLR);
    write32(base + PREF_UNIT_ADDR_HI, 0);
    write32(base + PREF_UNIT_ADDR_LO, ring_phys);
    write16(base + PREF_UNIT_LAST_IDX, last_index);
    write32(base + PREF_UNIT_CTRL, PREF_UNIT_OP_ON);
    (void)read32(base + PREF_UNIT_CTRL);
}

/**
 * @brief Initialize the queue for the specified queue number.
 * @param queue The queue number.
 */
//static void queue_init(const uint16_t queue)
//{
//    const uint16_t base = (uint16_t)(B8_Q_REGS + queue);
//
//	write32(base + Q_CSR, BMU_CLR_RESET);
//	while (read32(base + Q_CSR) & BMU_OP_ON)
//	{
//		io_wait();
//	}
//
//    //write32(base + Q_CSR, BMU_CLR_RESET);
//    write32(base + Q_CSR, BMU_FIFO_ENA | BMU_OP_ON | BMU_FIFO_OP_ON);
//    write32(base + Q_CSR, read32(base + Q_CSR) | BMU_START);
//    write16(base + Q_WM, 0x0600);
//}
static void queue_init(const uint16_t queue)
{
	const uint16_t base = (uint16_t)(B8_Q_REGS + queue);

	write32(base + Q_CSR, BMU_CLR_RESET);
	while (read32(base + Q_CSR) & BMU_OP_ON)
	{
		io_wait();
	}

	write32(base + Q_CSR, BMU_FIFO_ENA);
	write32(base + Q_CSR, BMU_OP_ON);
	write16(base + Q_WM, 0x0040);
	write32(base + Q_CSR, BMU_START);
}

/**
 * @brief Initialize the RAM buffer for the specified queue.
 * @param queue The queue number.
 * @param start_kb The starting address of the buffer in kilobytes.
 * @param size_kb The size of the buffer in kilobytes.
 */
static void ram_buffer_init(const uint16_t queue, const uint32_t start_kb, const uint32_t size_kb)
{
	const uint16_t base = (uint16_t)(B16_RAM_REGS + queue);
	const uint32_t start = start_kb * 8;
	const uint32_t space = size_kb * 8;

	write8(base + RB_CTRL, RB_RST_CLR);   /* bring RAM buffer out of reset */
	write32(base + RB_START, start);
	write32(base + RB_END, start + space - 1);
	write32(base + RB_WP, start);
	write32(base + RB_RP, start);

	uint8_t ctrl = RB_ENA_OP_MD;
	if (queue == Q_XA1)
	{
		ctrl |= RB_ENA_STFWD;
	}
	write8(base + RB_CTRL, ctrl);
}
/**
 * @brief Drain the status ring and process completed descriptors.
 */
static void drain_status_ring(void)
{
    uint16_t rx_to_requeue = 0;

    for (uint16_t processed = 0; processed < YUKON_STATUS_COUNT; processed++)
    {
        yukon_status_le_t* status = &g_yukon.status_ring[g_yukon.status_consumer];
        const uint8_t opcode = status->opcode;
        if (!(opcode & HW_OWNER))
        {
            break;
        }

        const uint8_t operation = opcode & (uint8_t)~HW_OWNER;
        const uint16_t length = status->length;
        const uint32_t report = status->status;
        g_yukon.debug.status_count++;
        g_yukon.debug.last_status = report;
        g_yukon.debug.last_status_length = length;
        g_yukon.debug.last_status_opcode = operation;

        if (operation == OP_RXSTAT)
        {
            g_yukon.debug.rx_status_count++;
            const uint16_t slot = g_yukon.rx_consumer;
            if (length >= 14 && length <= YUKON_FRAME_SIZE)
            {
                g_yukon.debug.rx_valid_count++;
                net_stack_handle_frame(g_yukon.rx_buffers[slot], length);
            }
            else
            {
                g_yukon.debug.rx_bad_length_count++;
            }
            const uint16_t descriptor = g_yukon.rx_producer;
            g_yukon.rx_ring[descriptor].address = g_yukon.rx_buffer_phys[slot];
            g_yukon.rx_ring[descriptor].length = YUKON_FRAME_SIZE;
            g_yukon.rx_ring[descriptor].control = 0;
            //g_yukon.rx_ring[descriptor].opcode = OP_PACKET | HW_OWNER;
        	g_yukon.rx_ring[descriptor].opcode = OP_RXADDR | HW_OWNER;
			g_yukon.rx_consumer = (uint16_t)((slot + 1) % YUKON_RX_COUNT);
			g_yukon.rx_producer = (uint16_t)((g_yukon.rx_producer + 1) % YUKON_RX_RING_COUNT);
            rx_to_requeue++;
        }
        else if (operation == OP_TXINDEXLE)
        {
            g_yukon.debug.tx_complete_count++;
            const uint16_t completed = (uint16_t)(report & 0x0FFF);
            if (completed < YUKON_TX_COUNT)
            {
                g_yukon.tx_consumer = completed;
            }
        }

        status->opcode = 0;
        g_yukon.status_consumer = (uint16_t)((g_yukon.status_consumer + 1) % YUKON_STATUS_COUNT);
        g_yukon.debug.status_consumer = g_yukon.status_consumer;
    }

    if (rx_to_requeue)
    {
        ASM_V("" ::: "memory");
        write16((Y2_B8_PREF_REGS + Q_R1 + PREF_UNIT_PUT_IDX), g_yukon.rx_producer);
    }
    write32(STAT_CTRL, SC_STAT_CLR_IRQ);
    (void)read32(B0_Y2_SP_LISR);
}

/**
 * @brief Interrupt handler for the Yukon-II device.
 * @param regs Pointer to the CPU registers at the time of the interrupt.
 */
static void yukon_irq_handler(struct registers* regs)
{
    UNUSED(regs);

    const uint32_t source = read32(B0_Y2_SP_ISRC2);
    if (source == 0 || source == 0xFFFFFFFF)
    {
        write32(B0_Y2_SP_ICR, 2);
        return;
    }

	log_info_fmt("Yukon-II IRQ: source=0x%x", source);

    if (source & Y2_IS_STAT_BMU)
    {
        drain_status_ring();
    }
    if (source & Y2_IS_IRQ_PHY1)
    {
        (void)read16(BASE_GMAC_1 + GMAC_IRQ_SRC);
    }
    if (source & Y2_IS_IRQ_MAC1)
    {
        (void)read16(BASE_GMAC_1 + GMAC_IRQ_SRC);
    }
    if (source & Y2_IS_CHK_RX1)
    {
        write32((uint16_t)(B8_Q_REGS + Q_R1 + Q_CSR), BMU_CLR_IRQ_CHK);
    }
    if (source & Y2_IS_CHK_TXA1)
    {
        write32((uint16_t)(B8_Q_REGS + Q_XA1 + Q_CSR), BMU_CLR_IRQ_CHK);
    }
    (void)read32(B0_Y2_SP_LISR);
}

/**
 * @brief Find the Yukon-II device in the PCI bus.
 * @return A pointer to the found device, or NULL if not found.
 */
static struct pci_device* find_yukon_device(void)
{
    return pci_find_device_by_id(YUKON_VENDOR_ID, YUKON_DEVICE_ID);
}

bool yukon2_init(void)
{
    memset(&g_yukon, 0, sizeof(g_yukon));

    struct pci_device* dev = find_yukon_device();
    if (!dev)
    {
        return false;
    }
    if (dev->interrupt_line < 3 || dev->interrupt_line >= 16)
    {
        log_error_fmt("Yukon-II has unsupported/reserved legacy IRQ line %d", dev->interrupt_line);
        return false;
    }

    uint8_t is_io = 0;
    const uint32_t mmio_phys = pci_get_bar(dev, 0, &is_io) & ~0x0Fu;
    if (is_io || mmio_phys == 0)
    {
        log_error("Yukon-II BAR0 is not a usable memory BAR");
        return false;
    }

    g_yukon.mmio = (volatile uint8_t*)vmm_map_temp(mmio_phys, YUKON_MMIO_SIZE);
    if (!g_yukon.mmio)
    {
        log_error("Yukon-II failed to map its MMIO registers");
        return false;
    }

    uint16_t command = pci_config_read_word(dev->bus, dev->device, dev->function, PCI_REG_COMMAND);
    pci_config_write_word(dev->bus, dev->device, dev->function, PCI_REG_COMMAND, (uint16_t)(command | 0x0006));
    pci_enable_bus_mastering(dev);

    write8(B0_CTST, 0x01);
    write8(B0_CTST, CS_RST_CLR);
    write8(B0_CTST, CS_MRST_CLR);

    const uint8_t chip_id = read8(B2_CHIP_ID);
    if (chip_id != 0xB7 && chip_id != 0xB8)
    {
        log_error_fmt("Yukon-II PCI ID matched but unsupported chip ID 0x%x", chip_id);
        return false;
    }

    g_phy_addr = (uint8_t)((read16(BASE_GMAC_1 + GM_PHY_ADDR) >> 8) & 0x1F);
    log_info_fmt("Yukon-II PHY address = %u", g_phy_addr);

    write8(B2_TST_CTRL1, TST_CFG_WRITE_ON);
    write8(B2_TST_CTRL1, TST_CFG_WRITE_OFF);

    write8(GMAC_LINK_CTRL, GMLC_RST_SET);
    write8(GMAC_LINK_CTRL, GMLC_RST_CLR);
    write8(GPHY_CTRL, GPC_RST_SET);
    write8(GPHY_CTRL, GPC_RST_CLR);
	write8(GMAC_CTRL, GMC_RST_SET);
    write8(GMAC_CTRL, GMC_RST_CLR);

    /*
     * GMAC speed/duplex init — EARLY.
     *
     * Write only speed/duplex here, while the MAC is still coming out of
     * reset. Hardware latches these bits but drops PROM_ENA if it is written
     * before the MAC has seen link. TX_ENA / RX_ENA / PROM_ENA are added
     * later via read-modify-write after link is confirmed up.
     */
    write_gmac16(GM_GP_CTRL, 0);
    write_gmac16(GM_GP_CTRL, GM_GPCR_DUP_FULL | GM_GPCR_SPEED_100 | GM_GPCR_SPEED_1000);
    //write_gmac16(GM_GP_CTRL, GM_GPCR_DUP_FULL | GM_GPCR_SPEED_100);
    (void)read16(BASE_GMAC_1 + GMAC_IRQ_SRC);
    log_info_fmt("Yukon-II GM_GP_CTRL early  = 0x%x",
                 read16(BASE_GMAC_1 + GM_GP_CTRL));

    for (uint8_t i = 0; i < sizeof(g_yukon.mac); i++)
    {
        g_yukon.mac[i] = read8((uint16_t)(B2_MAC_1 + i));
    }
    if ((g_yukon.mac[0] & 1) || (g_yukon.mac[0] == 0 && g_yukon.mac[1] == 0 &&
        g_yukon.mac[2] == 0 && g_yukon.mac[3] == 0 && g_yukon.mac[4] == 0 &&
        g_yukon.mac[5] == 0))
    {
        log_error("Yukon-II reported an invalid hardware MAC address");
        return false;
    }
    write_gmac_address(GM_SRC_ADDR_1L, g_yukon.mac);
    write_gmac_address(GM_SRC_ADDR_2L, g_yukon.mac);

    write8(GMAC_IRQ_SRC, 0xFF);
    write8(GMAC_IRQ_MSK, 0);

    write_gmac16(GM_TX_CTRL, 0);
    write_gmac16(GM_RX_CTRL, GM_RXCR_UCF_ENA | GM_RXCR_MCF_ENA | GM_RXCR_CRC_DIS);
    write_gmac16(GM_TX_FLOW_CTRL, 0xFFFF);
    //write_gmac16(GM_SERIAL_MODE, GM_SMOD_VLAN_ENA);
    write_gmac16(GM_SERIAL_MODE, GM_SMOD_VLAN_ENA | GM_SMOD_GMII_MODE);

    write8(RX_GMF_CTRL_T, GMF_RST_CLR);
    write32(RX_GMF_CTRL_T, read32(RX_GMF_CTRL_T) | GMF_OPER_ON | GMF_RX_F_FL_ON);
    //write16(RX_GMF_FL_MSK, GMR_FS_ANY_ERR);
    write16(RX_GMF_FL_MSK, 0);
    write16(RX_GMF_FL_THR, 0x000B);
    //write16(RX_GMF_TR_THR, 378);
	write16(RX_GMF_TR_THR, 0x05EE);   /* 1518 bytes — standard MTU */
	write8(TX_GMF_CTRL_T, GMF_RST_CLR);
    write32(TX_GMF_CTRL_T, read32(TX_GMF_CTRL_T) | GMF_OPER_ON);

    for (uint8_t i = 0; i < 4; i++)
    {
        write_gmac16((uint16_t)(GM_MC_ADDR_H1 + i * 4), 0xFFFF);
    }

    if (!phy_write(PHY_AN_ADV, PHY_AN_CSMA | PHY_AN_10_HALF | PHY_AN_10_FULL | PHY_AN_100_HALF | PHY_AN_100_FULL) ||
        !phy_write(PHY_CTRL, PHY_CTRL_ANE | PHY_CTRL_RE_CFG))
    {
        log_error("Yukon-II PHY management timed out during autonegotiation setup");
        return false;
    }

	log_info_fmt("Yukon-II entering PHY poll loop");
    uint16_t phy_stat = 0;
    for (int attempt = 0; attempt < 50; attempt++)
    {
        if (phy_read(PHY_MARV_PHY_STAT, &phy_stat) &&
            (phy_stat & PHY_STAT_LINK) &&
            (phy_stat & PHY_STAT_RESOLVED))
        {
            break;
        }
        for (int i = 0; i < 50000; i++)
        {
            io_wait();
        }
    }
	log_info_fmt("Yukon-II PHY poll loop done");
    log_info_fmt("Yukon-II PHY status=0x%x link=%u an=%u",
                 phy_stat,
                 !!(phy_stat & PHY_STAT_LINK),
                 !!(phy_stat & PHY_STAT_RESOLVED));

    clear_mib_counters();

    uint32_t status_phys = 0;
    g_yukon.status_ring = (yukon_status_le_t*)alloc_dma_page(&status_phys);
    if (!g_yukon.status_ring)
    {
        log_error("Yukon-II failed to allocate status ring");
        return false;
    }
    g_yukon.status_ring_phys = status_phys;

    uint32_t rx_phys = 0;
    g_yukon.rx_ring = (yukon_le_t*)alloc_dma_page(&rx_phys);
    if (!g_yukon.rx_ring)
    {
        log_error("Yukon-II failed to allocate RX descriptor ring");
        return false;
    }
    g_yukon.rx_ring_phys = rx_phys;

    for (uint16_t i = 0; i < YUKON_RX_COUNT; i++)
    {
        g_yukon.rx_buffers[i] = (uint8_t*)alloc_dma_page(&g_yukon.rx_buffer_phys[i]);
        if (!g_yukon.rx_buffers[i])
        {
            log_error_fmt("Yukon-II failed to allocate RX buffer %d", i);
            return false;
        }
    }

    uint32_t tx_phys = 0;
    g_yukon.tx_ring = (yukon_le_t*)alloc_dma_page(&tx_phys);
    if (!g_yukon.tx_ring)
    {
        log_error("Yukon-II failed to allocate TX descriptor ring");
        return false;
    }
    g_yukon.tx_ring_phys = tx_phys;

    for (uint16_t i = 0; i < YUKON_TX_COUNT; i++)
    {
        g_yukon.tx_buffers[i] = (uint8_t*)alloc_dma_page(&g_yukon.tx_buffer_phys[i]);
        if (!g_yukon.tx_buffers[i])
        {
            log_error_fmt("Yukon-II failed to allocate TX buffer %d", i);
            return false;
        }
    }

    //g_yukon.tx_ring[0].address = 0;
    //g_yukon.tx_ring[0].opcode = OP_ADDR64 | HW_OWNER;
    //g_yukon.tx_producer = 1;
    //g_yukon.tx_consumer = 1;
	g_yukon.tx_ring[0].address = g_yukon.tx_ring_phys;
	g_yukon.tx_ring[0].length = YUKON_TX_COUNT - 1;
	g_yukon.tx_ring[0].opcode = OP_ADDR64 | HW_OWNER;
	g_yukon.tx_producer = 1;
	g_yukon.tx_consumer = 1;

	log_info_fmt("B2_E_0 = 0x%x", read8(B2_E_0));
    //const uint32_t ram_kb = (uint32_t)read8(B2_E_0) * 4;
	const uint32_t ram_kb = 64;
    if (ram_kb)
    {
        const uint32_t rx_kb = ram_kb < 16 ? ram_kb / 2 : 8 + (2 * (ram_kb - 16)) / 3;
        ram_buffer_init(Q_R1, 0, rx_kb);
		log_info_fmt("RAM Q%d: start=%u end=%u", Q_R1, read32(B16_RAM_REGS + Q_R1 + RB_START), read32(B16_RAM_REGS + Q_R1 + RB_END));
        ram_buffer_init(Q_XA1, rx_kb, ram_kb - rx_kb);
		log_info_fmt("RAM Q%d: start=%u end=%u", Q_XA1, read32(B16_RAM_REGS + Q_XA1 + RB_START), read32(B16_RAM_REGS + Q_XA1 + RB_END));
    }

    queue_init(Q_R1);
	log_info_fmt("R1 CSR after init = 0x%x", read32(B8_Q_REGS + Q_R1 + Q_CSR));
    queue_init(Q_XA1);
	log_info_fmt("XA1 CSR after init = 0x%x", read32(B8_Q_REGS + Q_XA1 + Q_CSR));
    prefetch_init(Q_R1, g_yukon.rx_ring_phys, YUKON_RX_RING_COUNT - 1);
    prefetch_init(Q_XA1, g_yukon.tx_ring_phys, YUKON_TX_COUNT - 1);

    //g_yukon.rx_consumer = 0;
    //g_yukon.rx_producer = YUKON_RX_COUNT;
    //for (uint16_t i = 0; i < YUKON_RX_COUNT; i++)
    //{
    //    g_yukon.rx_ring[i].address = g_yukon.rx_buffer_phys[i];
    //    g_yukon.rx_ring[i].length = YUKON_FRAME_SIZE;
    //    g_yukon.rx_ring[i].control = 0;
    //    g_yukon.rx_ring[i].opcode = OP_RXADDR | HW_OWNER;
    //}
	g_yukon.rx_ring[0].address = g_yukon.rx_ring_phys;
	g_yukon.rx_ring[0].length = YUKON_RX_COUNT - 1;
	g_yukon.rx_ring[0].opcode = OP_ADDR64 | HW_OWNER;

	for (uint16_t i = 1; i < YUKON_RX_COUNT; i++)
	{
		g_yukon.rx_ring[i].address = g_yukon.rx_buffer_phys[i - 1];
		g_yukon.rx_ring[i].length = YUKON_FRAME_SIZE;
		g_yukon.rx_ring[i].control = 0;
		g_yukon.rx_ring[i].opcode = OP_RXADDR | HW_OWNER;
	}

	g_yukon.rx_consumer = 1;
	g_yukon.rx_producer = 1;

    write32(STAT_CTRL, SC_STAT_RST_CLR);
    write32(STAT_CTRL, SC_STAT_OP_ON);
    write32(STAT_LIST_ADDR_HI, 0);
    write32(STAT_LIST_ADDR_LO, g_yukon.status_ring_phys);
    write16(STAT_LAST_IDX, YUKON_STATUS_COUNT - 1);
    write8(STAT_FIFO_WM, 1);
    write8(STAT_FIFO_ISR_WM, 1);
    const uint32_t chip_mhz = chip_id == 0xB8 ? 50 : 100;
    write32(STAT_TX_TIMER_INI, chip_mhz * 1000);
    write32(STAT_ISR_TIMER_INI, chip_mhz * 20);
    write32(STAT_LEV_TIMER_INI, chip_mhz * 100);
    write32(STAT_CTRL, SC_STAT_OP_ON);
    write8(STAT_TX_TIMER_CTRL, TIM_START);
    write8(STAT_ISR_TIMER_CTRL, TIM_START);
    write8(STAT_LEV_TIMER_CTRL, TIM_START);
    write32(RX_GMF_CTRL_T,read32(RX_GMF_CTRL_T) | GMF_OPER_ON | GMF_RX_F_FL_ON | RX_TRUNC_ON);

    ASM_V("" ::: "memory");
    //write16((Y2_B8_PREF_REGS + Q_R1 + PREF_UNIT_PUT_IDX), g_yukon.rx_producer);
	write16((Y2_B8_PREF_REGS + Q_R1 + PREF_UNIT_PUT_IDX), YUKON_RX_COUNT);
	write16((Y2_B8_PREF_REGS + Q_XA1 + PREF_UNIT_PUT_IDX), g_yukon.tx_producer);

    g_yukon.irq_line = dev->interrupt_line;
    register_interrupt_handler((uint8_t)(PIC1_VECTOR_OFFSET + g_yukon.irq_line), yukon_irq_handler);

    {
	    uint16_t port = PIC1_DATA;
    	uint16_t irq = g_yukon.irq_line;
    	if (irq >= 8)
    	{
			port = PIC2_DATA;
			irq -= 8;
    	}
    	const uint8_t mask = inb(port) &~((uint8_t)(1 << irq));
    	outb(port, mask);
    }

    /* Keep device interrupts masked until status-ring servicing is stable. */
    //write32(B0_IMSK, 0);
	write32(B0_IMSK, Y2_IS_BASE | Y2_IS_PORT_1); // TODO adrgos maybe undo this

    /*
     * GMAC TX/RX/promiscuous enable — LATE, after link is confirmed up.
     * Read-modify-write so the speed/duplex bits set earlier are preserved.
     */
    {
        uint16_t gmac = read16(BASE_GMAC_1 + GM_GP_CTRL);
        gmac |= GM_GPCR_TX_ENA | GM_GPCR_RX_ENA | GM_GPCR_PROM_ENA;
        write_gmac16(GM_GP_CTRL, gmac);
        (void)read16(BASE_GMAC_1 + GMAC_IRQ_SRC);
        log_info_fmt("Yukon-II GM_GP_CTRL late   = 0x%x",read16(BASE_GMAC_1 + GM_GP_CTRL));
    }

    g_yukon.present = true;
    log_info_fmt("Yukon-II 88E8038 initialized: mmio=0x%x irq=%d mac=%x:%x:%x:%x:%x:%x",
                 mmio_phys, g_yukon.irq_line,
                 g_yukon.mac[0], g_yukon.mac[1], g_yukon.mac[2],
                 g_yukon.mac[3], g_yukon.mac[4], g_yukon.mac[5]);

	//uint16_t bmcr = 0;
	//if (phy_read(PHY_CTRL, &bmcr))
	//{
	//	bmcr |= (1u << 14);   /* BMCR_LOOPBACK = enable */
	//	phy_write(PHY_CTRL, bmcr);
	//	log_info_fmt("Yukon-II: PHY loopback enabled, BMCR=0x%x", bmcr);
	//}

    return true;
}

bool yukon2_is_present(void)
{
    return g_yukon.present;
}

void yukon2_poll(void)
{
    if (g_yukon.present)
    {
        g_yukon.debug.poll_count++;
        g_yukon.debug.rx_producer = g_yukon.rx_producer;
        drain_status_ring();
    }
}

bool yukon2_get_debug_status(network_debug_status_t* out_status)
{
    if (!g_yukon.present || !out_status)
    {
        return false;
    }

    *out_status = g_yukon.debug;
    out_status->status_put_index = read16(STAT_PUT_IDX);
    out_status->status_pending_opcode = g_yukon.status_ring[g_yukon.status_consumer].opcode;
    out_status->rx_get_index = read16((Y2_B8_PREF_REGS + Q_R1 + PREF_UNIT_GET_IDX));
    out_status->rx_put_index = read16((Y2_B8_PREF_REGS + Q_R1 + PREF_UNIT_PUT_IDX));
    out_status->status_consumer = g_yukon.status_consumer;
    out_status->rx_producer = g_yukon.rx_producer;
    out_status->rx_queue_csr = read32((B8_Q_REGS + Q_R1 + Q_CSR));
    out_status->gmac_control = read16(BASE_GMAC_1 + GM_GP_CTRL);
    out_status->mac_rx_unicast_count = read32(BASE_GMAC_1 + GM_RXF_UC_OK);
    out_status->mac_rx_broadcast_count = read32(BASE_GMAC_1 + GM_RXF_BC_OK);
    out_status->mac_rx_fifo_overflow_count = read32(BASE_GMAC_1 + GM_RXE_FIFO_OV);
	out_status->q_xa1_csr = read32((uint16_t)(B8_Q_REGS + Q_XA1 + Q_CSR));
	out_status->pref_ctrl_r1 = read16((uint16_t)(Y2_B8_PREF_REGS + Q_R1 + PREF_UNIT_CTRL));
	out_status->tx_get_index = read16((uint16_t)(Y2_B8_PREF_REGS + Q_XA1 + PREF_UNIT_GET_IDX));
	out_status->tx_put_index = read16((uint16_t)(Y2_B8_PREF_REGS + Q_XA1 + PREF_UNIT_PUT_IDX));
	out_status->pref_ctrl_xa1 = read16((uint16_t)(Y2_B8_PREF_REGS + Q_XA1 + PREF_UNIT_CTRL));
	out_status->rb_ctrl_r1 = read8(B16_RAM_REGS + Q_R1 + RB_CTRL);
	out_status->rb_ctrl_xa1 = read8(B16_RAM_REGS + Q_XA1 + RB_CTRL);
	out_status->rb_wp_r1 = read32(B16_RAM_REGS + Q_R1 + RB_WP);
	out_status->rb_rp_r1 = read32(B16_RAM_REGS + Q_R1 + RB_RP);
	out_status->rb_wp_xa1 = read32(B16_RAM_REGS + Q_XA1 + RB_WP);
	out_status->rb_rp_xa1 = read32(B16_RAM_REGS + Q_XA1 + RB_RP);
	out_status->gmac_rx_ctrl = read16(BASE_GMAC_1 + GM_RX_CTRL);
	out_status->gmac_tx_ctrl = read16(BASE_GMAC_1 + GM_TX_CTRL);
	out_status->gmac_serial = read16(BASE_GMAC_1 + GM_SERIAL_MODE);
	(void)phy_read(PHY_CTRL, &out_status->phy_ctrl_read);
	(void)phy_read(PHY_AN_ADV, &out_status->phy_anar_read);
    (void)phy_read(PHY_MARV_PHY_STAT, &out_status->phy_status);
    out_status->phy_smi_control = read16(BASE_GMAC_1 + GM_SMI_CTRL);
    return true;
}

void yukon2_get_traffic_stats(network_traffic_internal_t* out_traffic)
{
    if (!g_yukon.present || !out_traffic)
    {
        return;
    }

    out_traffic->rx_bytes = read32(BASE_GMAC_1 + GM_RXF_UC_OK);
    out_traffic->tx_bytes = read32(BASE_GMAC_1 + GM_TXF_UC_OK);
    out_traffic->rx_packets = read32(BASE_GMAC_1 + GM_RXF_UC_OK);
    out_traffic->tx_packets = read32(BASE_GMAC_1 + GM_TXF_UC_OK);
}

bool yukon2_get_mac_address(uint8_t* out_mac)
{
    if (!g_yukon.present || !out_mac)
    {
        return false;
    }

    memcpy(out_mac, g_yukon.mac, sizeof(g_yukon.mac));
    return true;
}

bool yukon2_send(const uint8_t* data, size_t length)
{
    if (!g_yukon.present || !data || length == 0 || length > YUKON_FRAME_SIZE)
    {
        return false;
    }

    const uint16_t next = (uint16_t)((g_yukon.tx_producer + 1) % YUKON_TX_COUNT);
    if (next == g_yukon.tx_consumer)
    {
        log_warn("Yukon-II TX ring full, dropping frame");
        return false;
    }

    const uint16_t slot = g_yukon.tx_producer;
    memcpy(g_yukon.tx_buffers[slot], data, length);
    g_yukon.tx_ring[slot].address = g_yukon.tx_buffer_phys[slot];
    g_yukon.tx_ring[slot].length = (uint16_t)length;
    //g_yukon.tx_ring[slot].control = 1u << 7;
    g_yukon.tx_ring[slot].control = 0; // todo adrgos maybe undo this and use above
    g_yukon.tx_ring[slot].opcode = OP_PACKET | HW_OWNER;
    g_yukon.tx_producer = next;
    g_yukon.debug.tx_submit_count++;

    ASM_V("" ::: "memory");
    write16((Y2_B8_PREF_REGS + Q_XA1 + PREF_UNIT_PUT_IDX), g_yukon.tx_producer);
    return true;
}

bool yukon2_phy_read(const uint8_t reg, uint16_t* out_value)
{
	return phy_read(reg, out_value);
}

bool yukon2_phy_write(const uint8_t reg, const uint16_t value)
{
	return phy_write(reg, value);
}