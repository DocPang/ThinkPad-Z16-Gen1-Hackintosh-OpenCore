#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSDictionary.h>

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC
#define NB_SMN_ADDR_REG 0xB8
#define NB_SMN_DATA_REG 0xBC

#define MP1_C2PMSG_MSG  0x03B10528u
#define MP1_C2PMSG_RESP 0x03B10578u
#define MP1_C2PMSG_ARG0 0x03B10998u

#define SMU_MSG_TEST       0x01u
#define SMU_MSG_STAPM      0x14u
#define SMU_MSG_FAST_PPT   0x15u
#define SMU_MSG_SLOW_PPT   0x16u
#define SMU_MSG_TCTL_TEMP  0x19u
#define SMU_RESP_OK        0x01u

static inline void k_outl(uint16_t port, uint32_t val) {
    __asm__ __volatile__("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint32_t k_inl(uint16_t port) {
    uint32_t val;
    __asm__ __volatile__("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline uint32_t k_pci_read32_00(uint8_t reg) {
    k_outl(PCI_CONFIG_ADDR, 0x80000000u | ((uint32_t)(reg & 0xFCu)));
    return k_inl(PCI_CONFIG_DATA);
}

static inline void k_pci_write32_00(uint8_t reg, uint32_t val) {
    k_outl(PCI_CONFIG_ADDR, 0x80000000u | ((uint32_t)(reg & 0xFCu)));
    k_outl(PCI_CONFIG_DATA, val);
}

static inline uint32_t k_smn_read32(uint32_t addr) {
    k_pci_write32_00(NB_SMN_ADDR_REG, addr);
    return k_pci_read32_00(NB_SMN_DATA_REG);
}

static inline void k_smn_write32(uint32_t addr, uint32_t val) {
    k_pci_write32_00(NB_SMN_ADDR_REG, addr);
    k_pci_write32_00(NB_SMN_DATA_REG, val);
}

static uint32_t k_smu_send(uint32_t msg, uint32_t arg0) {
    uint32_t resp = 0;
    for (uint32_t i = 0; i < 200000u; i++) {
        resp = k_smn_read32(MP1_C2PMSG_RESP);
        if (resp != 0u) break;
        __asm__ __volatile__("pause");
    }
    k_smn_write32(MP1_C2PMSG_RESP, 0u);
    k_smn_write32(MP1_C2PMSG_ARG0 + 0u,  arg0);
    k_smn_write32(MP1_C2PMSG_ARG0 + 4u,  0u);
    k_smn_write32(MP1_C2PMSG_ARG0 + 8u,  0u);
    k_smn_write32(MP1_C2PMSG_ARG0 + 12u, 0u);
    k_smn_write32(MP1_C2PMSG_ARG0 + 16u, 0u);
    k_smn_write32(MP1_C2PMSG_ARG0 + 20u, 0u);
    k_smn_write32(MP1_C2PMSG_MSG, msg);

    resp = 0u;
    for (uint32_t i = 0; i < 1000000u; i++) {
        resp = k_smn_read32(MP1_C2PMSG_RESP);
        if (resp != 0u) break;
        __asm__ __volatile__("pause");
    }
    return resp;
}

class Z16BootUnlock : public IOService {
    OSDeclareDefaultStructors(Z16BootUnlock);
private:
    IOWorkLoop *workLoop = nullptr;
    IOTimerEventSource *timer = nullptr;
    void applyLimits(uint32_t stapm_mw, uint32_t fast_mw, uint32_t slow_mw, uint32_t tctl_c, const char *phase);
    void onUnlockTimer(IOTimerEventSource *sender);
public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    IOReturn setProperties(OSObject *properties) override;
};

#define super IOService
OSDefineMetaClassAndStructors(Z16BootUnlock, IOService);

void Z16BootUnlock::applyLimits(uint32_t stapm_mw, uint32_t fast_mw, uint32_t slow_mw, uint32_t tctl_c, const char *phase) {
    uint32_t vid_did = k_pci_read32_00(0x00);
    setProperty("nb_vid_did", vid_did, 32);
    if ((vid_did & 0xFFFFu) != 0x1022u) {
        setProperty("Z16BootCapPhase", "skipped_non_amd");
        return;
    }

    uint32_t rc_test = k_smu_send(SMU_MSG_TEST, 0u);
    setProperty("rc_test", rc_test, 32);
    if (rc_test != SMU_RESP_OK) {
        setProperty("Z16BootCapPhase", "smu_test_failed");
        return;
    }

    uint32_t rc_stapm = k_smu_send(SMU_MSG_STAPM, stapm_mw);
    uint32_t rc_fast  = k_smu_send(SMU_MSG_FAST_PPT, fast_mw);
    uint32_t rc_slow  = k_smu_send(SMU_MSG_SLOW_PPT, slow_mw);
    uint32_t rc_tctl  = k_smu_send(SMU_MSG_TCTL_TEMP, tctl_c);

    setProperty("rc_stapm", rc_stapm, 32);
    setProperty("rc_fast",  rc_fast,  32);
    setProperty("rc_slow",  rc_slow,  32);
    setProperty("rc_tctl",  rc_tctl,  32);
    setProperty("stapm_mw", stapm_mw, 32);
    setProperty("fast_mw",  fast_mw,  32);
    setProperty("slow_mw",  slow_mw,  32);
    setProperty("tctl_c",   tctl_c,   32);
    setProperty("Z16BootCapPhase", phase);
    IOLog("Z16BootUnlock: %s stapm=%u fast=%u slow=%u tctl=%u rc=(%u,%u,%u,%u)\n",
          phase, stapm_mw, fast_mw, slow_mw, tctl_c, rc_stapm, rc_fast, rc_slow, rc_tctl);
}

void Z16BootUnlock::onUnlockTimer(IOTimerEventSource *sender) {
    (void)sender;
    applyLimits(45000u, 54000u, 45000u, 95u, "unlocked_45s");
}

bool Z16BootUnlock::start(IOService *provider) {
    if (!super::start(provider)) return false;

    setProperty("Z16BootCapPhase", "boot_capped_waiting_45s");
    workLoop = IOWorkLoop::workLoop();
    if (workLoop) {
        timer = IOTimerEventSource::timerEventSource(
            this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &Z16BootUnlock::onUnlockTimer));
        if (timer && workLoop->addEventSource(timer) == kIOReturnSuccess) {
            timer->setTimeoutMS(45000);
        }
    }
    registerService();
    return true;
}

void Z16BootUnlock::stop(IOService *provider) {
    if (timer) {
        timer->cancelTimeout();
        if (workLoop) workLoop->removeEventSource(timer);
        timer->release();
        timer = nullptr;
    }
    if (workLoop) {
        workLoop->release();
        workLoop = nullptr;
    }
    super::stop(provider);
}

IOReturn Z16BootUnlock::setProperties(OSObject *properties) {
    OSDictionary *dict = OSDynamicCast(OSDictionary, properties);
    if (!dict) return kIOReturnBadArgument;

    uint32_t w = 45u;
    uint32_t t = 95u;
    bool changed = false;

    if (OSNumber *numW = OSDynamicCast(OSNumber, dict->getObject("Z16PowerW"))) {
        uint32_t v = numW->unsigned32BitValue();
        if (v >= 15u && v <= 65u) { w = v; changed = true; }
    }
    if (OSNumber *numT = OSDynamicCast(OSNumber, dict->getObject("Z16TctlC"))) {
        uint32_t v = numT->unsigned32BitValue();
        if (v >= 65u && v <= 95u) { t = v; changed = true; }
    }
    if (changed) {
        applyLimits(w * 1000u, w * 1000u, w * 1000u, t, "manual_runtime");
        return kIOReturnSuccess;
    }
    return kIOReturnUnsupported;
}
