#pragma once
#include <stdint.h>

// AMD Yellow Carp (Rembrandt, PCI 1022:15e2 rev 0x60) ACP 6.0 MMIO offsets
// Relative to BAR0 (ACP_PHY_BASE_ADDRESS = 0x1240000)

static constexpr uint32_t ACP6X_PCI_REV_YC                  = 0x60;

// ATU (Address Translation Unit)
static constexpr uint32_t ACPAXI2AXI_ATU_PAGE_SIZE_GRP_1    = 0x0C00;
static constexpr uint32_t ACPAXI2AXI_ATU_BASE_ADDR_GRP_1    = 0x0C04;
static constexpr uint32_t ACPAXI2AXI_ATU_CTRL               = 0x0C40;

// Core Reset / Power / Clock
static constexpr uint32_t ACP_SOFT_RESET                    = 0x1000;
static constexpr uint32_t ACP_CONTROL                       = 0x1004;
static constexpr uint32_t ACP_STATUS                        = 0x1008;
static constexpr uint32_t ACP_PGFSM_CONTROL                 = 0x1024;
static constexpr uint32_t ACP_PGFSM_STATUS                  = 0x1028;
static constexpr uint32_t ACP_CLKMUX_SEL                    = 0x102C;

// External Interrupts
static constexpr uint32_t ACP_EXTERNAL_INTR_ENB             = 0x1A00;
static constexpr uint32_t ACP_EXTERNAL_INTR_CNTL            = 0x1A04;
static constexpr uint32_t ACP_EXTERNAL_INTR_STAT            = 0x1A0C;

// WOV / PDM DMA Registers
static constexpr uint32_t ACP_WOV_PDM_ENABLE                = 0x2C04;
static constexpr uint32_t ACP_WOV_PDM_DMA_ENABLE            = 0x2C08;
static constexpr uint32_t ACP_WOV_RX_RINGBUFADDR            = 0x2C0C;
static constexpr uint32_t ACP_WOV_RX_RINGBUFSIZE            = 0x2C10;
static constexpr uint32_t ACP_WOV_RX_LINKPOSITIONCNTR       = 0x2C14;
static constexpr uint32_t ACP_WOV_RX_LINEARPOSITIONCNTR_HI  = 0x2C18;
static constexpr uint32_t ACP_WOV_RX_LINEARPOSITIONCNTR_LO  = 0x2C1C;
static constexpr uint32_t ACP_WOV_RX_INTR_WATERMARK_SIZE    = 0x2C20;
static constexpr uint32_t ACP_WOV_PDM_FIFO_FLUSH            = 0x2C24;
static constexpr uint32_t ACP_WOV_PDM_NO_OF_CHANNELS        = 0x2C28;
static constexpr uint32_t ACP_WOV_PDM_DECIMATION_FACTOR     = 0x2C2C;
static constexpr uint32_t ACP_WOV_BUFFER_STATUS             = 0x2C58;
static constexpr uint32_t ACP_WOV_MISC_CTRL                 = 0x2C5C;
static constexpr uint32_t ACP_WOV_CLK_CTRL                  = 0x2C60;
static constexpr uint32_t ACP_WOV_ERROR_STATUS              = 0x2C68;

// Scratch / PTE SRAM window (0x1250000 - 0x1240000 = 0x10000)
static constexpr uint32_t ACP_SCRATCH_REG_0                 = 0x10000;

// Constants from Linux sound/soc/amd/yc/acp6x.h
static constexpr uint32_t ACP_SRAM_PTE_OFFSET               = 0x03800000;
static constexpr uint32_t PAGE_SIZE_4K_ENABLE               = 0x00000002;
static constexpr uint32_t PDM_PTE_OFFSET                    = 0x00000000;
static constexpr uint32_t ACP_MEM_WINDOW_START              = 0x04000000;

static constexpr uint32_t ACP_SOFT_RESET_AUDDONE_MASK       = 0x00010001;
static constexpr uint32_t ACP_PGFSM_CNTL_POWER_ON_MASK      = 0x00000001;
static constexpr uint32_t ACP_PGFSM_STATUS_MASK             = 0x00000003;
static constexpr uint32_t ACP_POWER_ON_IN_PROGRESS          = 0x00000001;

static constexpr uint32_t PDM_DMA_INTR_MASK                 = 0x00010000;
static constexpr uint32_t ACP_PDM_ENABLE                    = 0x00000001;
static constexpr uint32_t ACP_PDM_DISABLE                   = 0x00000000;
static constexpr uint32_t ACP_PDM_DMA_EN_STATUS             = 0x00000002;
static constexpr uint32_t ACP_PDM_CLK_FREQ_MASK             = 0x00000007;
static constexpr uint32_t ACP_WOV_GAIN_MASK                 = 0x00000018; // bits [4:3]
static constexpr uint32_t ACP_PDM_DECIMATION_FACTOR_48K     = 0x00000002;
static constexpr uint32_t ACP_PDM_CHANNELS_2CH              = 0x00000000;
