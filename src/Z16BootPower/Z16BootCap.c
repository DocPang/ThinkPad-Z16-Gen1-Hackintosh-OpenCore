#include <stdint.h>

/*
 * Z16BootCap.efi — Minimal OpenCore UEFI Driver for ThinkPad Z16 Gen 1 (AMD Rembrandt)
 * Caps APU package power to 35W (STAPM/Fast/Slow PPT) and Tctl to 80C before macOS boots.
 * Zero external imports, zero relocations, zero globals, bounded timeouts.
 */

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

#define NB_SMN_ADDR_REG 0xB8
#define NB_SMN_DATA_REG 0xBC

/* AMD Rembrandt (Family 19h Model 44h) MP1 SMU Mailbox (RyzenAdj nb_smu_ops.h) */
#define MP1_C2PMSG_MSG  0x03B10528u
#define MP1_C2PMSG_RESP 0x03B10578u
#define MP1_C2PMSG_ARG0 0x03B10998u

#define SMU_MSG_TEST       0x01u
#define SMU_MSG_STAPM      0x14u
#define SMU_MSG_FAST_PPT   0x15u
#define SMU_MSG_SLOW_PPT   0x16u
#define SMU_MSG_TCTL_TEMP  0x19u
#define SMU_RESP_OK        0x01u

static inline void outl(uint16_t port, uint32_t val) {
    __asm__ __volatile__("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint32_t inl(uint16_t port) {
    uint32_t val;
    __asm__ __volatile__("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline uint32_t pci_read32_00(uint8_t reg) {
    outl(PCI_CONFIG_ADDR, 0x80000000u | ((uint32_t)(reg & 0xFCu)));
    return inl(PCI_CONFIG_DATA);
}

static inline void pci_write32_00(uint8_t reg, uint32_t val) {
    outl(PCI_CONFIG_ADDR, 0x80000000u | ((uint32_t)(reg & 0xFCu)));
    outl(PCI_CONFIG_DATA, val);
}

static inline uint32_t smn_read32(uint32_t addr) {
    pci_write32_00(NB_SMN_ADDR_REG, addr);
    return pci_read32_00(NB_SMN_DATA_REG);
}

static inline void smn_write32(uint32_t addr, uint32_t val) {
    pci_write32_00(NB_SMN_ADDR_REG, addr);
    pci_write32_00(NB_SMN_DATA_REG, val);
}

static inline __attribute__((always_inline)) uint32_t smu_send_msg(uint32_t msg, uint32_t arg0) {
    /* Wait for any in-flight SMU command to finish */
    uint32_t resp = 0;
    for (uint32_t i = 0; i < 200000u; i++) {
        resp = smn_read32(MP1_C2PMSG_RESP);
        if (resp != 0u) break;
        __asm__ __volatile__("pause");
    }

    /* Clear response register */
    smn_write32(MP1_C2PMSG_RESP, 0u);

    /* Write arg0..arg5 */
    smn_write32(MP1_C2PMSG_ARG0 + 0u,  arg0);
    smn_write32(MP1_C2PMSG_ARG0 + 4u,  0u);
    smn_write32(MP1_C2PMSG_ARG0 + 8u,  0u);
    smn_write32(MP1_C2PMSG_ARG0 + 12u, 0u);
    smn_write32(MP1_C2PMSG_ARG0 + 16u, 0u);
    smn_write32(MP1_C2PMSG_ARG0 + 20u, 0u);

    /* Trigger SMU message */
    smn_write32(MP1_C2PMSG_MSG, msg);

    /* Poll for completion */
    resp = 0u;
    for (uint32_t i = 0; i < 1000000u; i++) {
        resp = smn_read32(MP1_C2PMSG_RESP);
        if (resp != 0u) break;
        __asm__ __volatile__("pause");
    }
    return resp;
}

__attribute__((ms_abi))
uint64_t EfiMain(void *ImageHandle, void *SystemTable) {
    (void)ImageHandle;
    (void)SystemTable;

    /* Safety check: PCI 00:00.0 must be AMD (0x1022) */
    uint32_t vid_did = pci_read32_00(0x00);
    if ((vid_did & 0xFFFFu) != 0x1022u) {
        return 0; /* EFI_SUCCESS */
    }

    /* Verify MP1 SMU responds to TestMessage */
    if (smu_send_msg(SMU_MSG_TEST, 0u) != SMU_RESP_OK) {
        return 0;
    }

    /* Cap boot power to 35W and thermal ceiling to 80C */
    smu_send_msg(SMU_MSG_STAPM,     35000u);
    smu_send_msg(SMU_MSG_FAST_PPT,  35000u);
    smu_send_msg(SMU_MSG_SLOW_PPT,  35000u);
    smu_send_msg(SMU_MSG_TCTL_TEMP, 80u);

    return 0; /* EFI_SUCCESS */
}
