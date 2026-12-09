#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/audio/IOAudioDevice.h>
#include <IOKit/audio/IOAudioEngine.h>
#include <IOKit/audio/IOAudioStream.h>
#include <IOKit/audio/IOAudioLevelControl.h>
#include <IOKit/audio/IOAudioToggleControl.h>
#include <IOKit/audio/IOAudioDefines.h>
#include <IOKit/audio/IOAudioTypes.h>
#include "acp6x_regs.h"

#define ACP_LOG(fmt, ...) IOLog("AmdAcpDmic: " fmt "\n", ##__VA_ARGS__)

static constexpr uint32_t kNumPages        = 16;          // 16 * 4KB = 64 KB ring buffer
static constexpr uint32_t kPageSize        = 4096;
static constexpr uint32_t kRingSizeBytes   = kNumPages * kPageSize;
static constexpr uint32_t kChannels        = 2;
static constexpr uint32_t kBytesPerSample  = 4;           // S32_LE from ACP PDM DMA
static constexpr uint32_t kFrameSizeBytes  = kChannels * kBytesPerSample; // 8 bytes/frame
static constexpr uint32_t kNumSampleFrames = kRingSizeBytes / kFrameSizeBytes; // 8192 frames (~170.7ms @ 48kHz)
static constexpr uint32_t kWatermarkBytes  = 4096;        // 512 frames (~10.67ms)
static constexpr uint32_t kSampleRate      = 48000;

class AmdAcpDmicDevice;

class AmdAcpDmicEngine : public IOAudioEngine {
    OSDeclareDefaultStructors(AmdAcpDmicEngine)

public:
    virtual bool init(AmdAcpDmicDevice *dev);
    virtual void free() override;
    virtual bool initHardware(IOService *provider) override;
    virtual void stop(IOService *provider) override;

    virtual IOReturn performAudioEngineStart() override;
    virtual IOReturn performAudioEngineStop() override;
    virtual UInt32 getCurrentSampleFrame() override;
    virtual IOReturn performFormatChange(IOAudioStream *audioStream,
                                         const IOAudioStreamFormat *newFormat,
                                         const IOAudioSampleRate *newSampleRate) override;
    virtual IOReturn clipOutputSamples(const void *mixBuf, void *sampleBuf,
                                       UInt32 firstSampleFrame, UInt32 numSampleFrames,
                                       const IOAudioStreamFormat *streamFormat,
                                       IOAudioStream *audioStream) override;
    virtual IOReturn convertInputSamples(const void *sampleBuf, void *destBuf,
                                         UInt32 firstSampleFrame, UInt32 numSampleFrames,
                                         const IOAudioStreamFormat *streamFormat,
                                         IOAudioStream *audioStream) override;

    void setGainPercent(uint32_t pct) { gainPercent = pct; }
    void setMuted(bool m) { muted = m; }

private:
    static void pollTimerFired(OSObject *owner, IOTimerEventSource *sender);
    void handlePollTimer();
    bool setupDmaAndPte();
    void teardownDma();

    AmdAcpDmicDevice *acpDev {nullptr};
    IOBufferMemoryDescriptor *dmaBuf {nullptr};
    IODMACommand *dmaCmd {nullptr};
    IOTimerEventSource *pollTimer {nullptr};
    int32_t *ringVirt {nullptr};
    uint64_t pagePhys[kNumPages] {};
    uint32_t lastLinkPos {0};
    uint32_t wrapCount {0};
    uint32_t nonZeroFrames {0};
    int32_t  peakSample {0};
    bool     running {false};
    uint32_t gainPercent {100};
    bool     muted {false};
};

class AmdAcpDmicDevice : public IOAudioDevice {
    OSDeclareDefaultStructors(AmdAcpDmicDevice)

public:
    virtual bool initHardware(IOService *provider) override;
    virtual void stop(IOService *provider) override;
    virtual void free() override;

    uint32_t mmioRead(uint32_t offset) const;
    void     mmioWrite(uint32_t offset, uint32_t val);

    bool acpPowerOnAndReset();
    void publishTelemetry(const char *key, uint64_t val);

private:
    static IOReturn gainChangedHandler(OSObject *target, IOAudioControl *control,
                                       SInt32 oldValue, SInt32 newValue);
    static IOReturn muteChangedHandler(OSObject *target, IOAudioControl *control,
                                       SInt32 oldValue, SInt32 newValue);

    IOPCIDevice *pciDev {nullptr};
    IOMemoryMap *mmioMap {nullptr};
    volatile uint8_t *mmioBase {nullptr};
    size_t mmioLen {0};
    AmdAcpDmicEngine *engine {nullptr};
};

// ============================================================================
// AmdAcpDmicDevice
// ============================================================================
OSDefineMetaClassAndStructors(AmdAcpDmicDevice, IOAudioDevice)

uint32_t AmdAcpDmicDevice::mmioRead(uint32_t offset) const {
    if (!mmioBase || offset + 4 > mmioLen) return 0xFFFFFFFFu;
    return *(volatile uint32_t *)(mmioBase + offset);
}

void AmdAcpDmicDevice::mmioWrite(uint32_t offset, uint32_t val) {
    if (!mmioBase || offset + 4 > mmioLen) return;
    *(volatile uint32_t *)(mmioBase + offset) = val;
}

void AmdAcpDmicDevice::publishTelemetry(const char *key, uint64_t val) {
    setProperty(key, val, 64);
}

bool AmdAcpDmicDevice::acpPowerOnAndReset() {
    uint32_t status = mmioRead(ACP_PGFSM_STATUS);
    publishTelemetry("AcpDmic_PrePgfs", status);

    if (status != 0) {
        if ((status & ACP_PGFSM_STATUS_MASK) != ACP_POWER_ON_IN_PROGRESS) {
            mmioWrite(ACP_PGFSM_CONTROL, ACP_PGFSM_CNTL_POWER_ON_MASK);
        }
        bool ok = false;
        for (int i = 0; i < 1000; i++) {
            status = mmioRead(ACP_PGFSM_STATUS);
            if (status == 0) { ok = true; break; }
            IODelay(10);
        }
        publishTelemetry("AcpDmic_PostPgfs", status);
        if (!ok) {
            ACP_LOG("PGFSM power-on timeout, status=0x%x", status);
            return false;
        }
    } else {
        publishTelemetry("AcpDmic_PostPgfs", 0);
    }

    // Enable ACP control
    mmioWrite(ACP_CONTROL, 0x01);

    // Soft reset
    mmioWrite(ACP_SOFT_RESET, 0x01);
    bool rst1 = false;
    for (int i = 0; i < 1000; i++) {
        uint32_t v = mmioRead(ACP_SOFT_RESET);
        if (v & ACP_SOFT_RESET_AUDDONE_MASK) { rst1 = true; break; }
        IODelay(10);
    }
    mmioWrite(ACP_SOFT_RESET, 0x00);
    bool rst2 = false;
    for (int i = 0; i < 1000; i++) {
        uint32_t v = mmioRead(ACP_SOFT_RESET);
        if (v == 0) { rst2 = true; break; }
        IODelay(10);
    }
    publishTelemetry("AcpDmic_ResetOK", (rst1 && rst2) ? 1 : 0);
    if (!rst1 || !rst2) {
        ACP_LOG("ACP soft reset failed (rst1=%d rst2=%d)", rst1, rst2);
        return false;
    }

    // Record clock mux without clobbering HDA shared clock domain
    uint32_t clkmux = mmioRead(ACP_CLKMUX_SEL);
    publishTelemetry("AcpDmic_ClkMux", clkmux);
    if (clkmux == 0) {
        mmioWrite(ACP_CLKMUX_SEL, 0x01);
        publishTelemetry("AcpDmic_ClkMuxAfter", mmioRead(ACP_CLKMUX_SEL));
    }

    // Keep external interrupts clean (we use deterministic 10ms timer polling for v0.1.0)
    mmioWrite(ACP_EXTERNAL_INTR_STAT, 0xFFFFFFFFu);
    mmioWrite(ACP_EXTERNAL_INTR_CNTL, 0x00);
    mmioWrite(ACP_EXTERNAL_INTR_ENB, 0x00);
    return true;
}

bool AmdAcpDmicDevice::initHardware(IOService *provider) {
    if (!IOAudioDevice::initHardware(provider)) return false;

    pciDev = OSDynamicCast(IOPCIDevice, provider);
    if (!pciDev) return false;

    uint16_t vid = pciDev->configRead16(kIOPCIConfigVendorID);
    uint16_t did = pciDev->configRead16(kIOPCIConfigDeviceID);
    uint8_t  rev = pciDev->configRead8(kIOPCIConfigRevisionID);

    setProperty("AcpDmic_Version", PLUGIN_VERSION);
    publishTelemetry("AcpDmic_Rev", rev);

    if (vid != 0x1022 || did != 0x15e2 || rev != ACP6X_PCI_REV_YC) {
        ACP_LOG("Unsupported ACP PCI %04x:%04x rev 0x%02x", vid, did, rev);
        return false;
    }

    pciDev->setMemoryEnable(true);
    pciDev->setBusMasterEnable(true);

    mmioMap = pciDev->mapDeviceMemoryWithIndex(0);
    if (!mmioMap) {
        ACP_LOG("Failed to map BAR0");
        return false;
    }
    mmioBase = reinterpret_cast<volatile uint8_t *>(mmioMap->getVirtualAddress());
    mmioLen  = mmioMap->getLength();
    publishTelemetry("AcpDmic_Bar0Len", mmioLen);

    if (!acpPowerOnAndReset()) {
        return false;
    }

    setDeviceName("AMD Internal Microphone");
    setDeviceShortName("Internal Mic");
    setManufacturerName("AMD ACP 6.0");

    engine = new AmdAcpDmicEngine;
    if (!engine || !engine->init(this)) {
        OSSafeReleaseNULL(engine);
        return false;
    }

    // Add input gain & mute controls
    IOAudioLevelControl *gainCtrl = IOAudioLevelControl::createVolumeControl(
        100, 0, 100, (-24 * 65536), (12 << 16),
        kIOAudioControlChannelIDAll, kIOAudioControlChannelNameAll,
        0, kIOAudioControlUsageInput);
    if (gainCtrl) {
        gainCtrl->setValueChangeHandler(gainChangedHandler, this);
        engine->addDefaultAudioControl(gainCtrl);
        gainCtrl->release();
    }

    IOAudioToggleControl *muteCtrl = IOAudioToggleControl::createMuteControl(
        false, kIOAudioControlChannelIDAll, kIOAudioControlChannelNameAll,
        0, kIOAudioControlUsageInput);
    if (muteCtrl) {
        muteCtrl->setValueChangeHandler(muteChangedHandler, this);
        engine->addDefaultAudioControl(muteCtrl);
        muteCtrl->release();
    }

    if (activateAudioEngine(engine) != kIOReturnSuccess) {
        ACP_LOG("activateAudioEngine failed");
        OSSafeReleaseNULL(engine);
        return false;
    }

    ACP_LOG("v%s ready (rev 0x%02x, BAR0=%zu bytes)", PLUGIN_VERSION, rev, mmioLen);
    return true;
}

IOReturn AmdAcpDmicDevice::gainChangedHandler(OSObject *target, IOAudioControl *,
                                              SInt32, SInt32 newValue) {
    auto *self = OSDynamicCast(AmdAcpDmicDevice, target);
    if (self && self->engine) {
        // 0..100 -> 0.0..4.0 linear boost so voice is loud and clear
        uint32_t pct = (newValue <= 0) ? 0u : static_cast<uint32_t>(newValue);
        self->engine->setGainPercent(pct);
    }
    return kIOReturnSuccess;
}

IOReturn AmdAcpDmicDevice::muteChangedHandler(OSObject *target, IOAudioControl *,
                                              SInt32, SInt32 newValue) {
    auto *self = OSDynamicCast(AmdAcpDmicDevice, target);
    if (self && self->engine) {
        self->engine->setMuted(newValue != 0);
    }
    return kIOReturnSuccess;
}

void AmdAcpDmicDevice::stop(IOService *provider) {
    // Do NOT clear ACP_CLKMUX_SEL (shared clock domain with HDA speakers)
    IOAudioDevice::stop(provider);
}

void AmdAcpDmicDevice::free() {
    OSSafeReleaseNULL(engine);
    OSSafeReleaseNULL(mmioMap);
    mmioBase = nullptr;
    mmioLen  = 0;
    IOAudioDevice::free();
}

// ============================================================================
// AmdAcpDmicEngine
// ============================================================================
OSDefineMetaClassAndStructors(AmdAcpDmicEngine, IOAudioEngine)

bool AmdAcpDmicEngine::init(AmdAcpDmicDevice *dev) {
    if (!IOAudioEngine::init(nullptr)) return false;
    acpDev = dev;
    return true;
}

void AmdAcpDmicEngine::free() {
    teardownDma();
    OSSafeReleaseNULL(pollTimer);
    IOAudioEngine::free();
}

bool AmdAcpDmicEngine::setupDmaAndPte() {
    dmaBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task,
        kIODirectionIn | kIOMemoryPhysicallyContiguous,
        kRingSizeBytes,
        0xFFFFFFFFFFFFF000ULL);
    if (!dmaBuf) {
        ACP_LOG("Failed to allocate 64KB DMA buffer");
        return false;
    }
    if (dmaBuf->prepare(kIODirectionIn) != kIOReturnSuccess) {
        ACP_LOG("Failed to prepare DMA buffer");
        return false;
    }

    ringVirt = reinterpret_cast<int32_t *>(dmaBuf->getBytesNoCopy());
    bzero(ringVirt, kRingSizeBytes);

    dmaCmd = IODMACommand::withSpecification(
        kIODMACommandOutputHost64, 64, 4096,
        IODMACommand::kMapped, kRingSizeBytes, 4096);
    if (!dmaCmd || dmaCmd->setMemoryDescriptor(dmaBuf, true) != kIOReturnSuccess) {
        ACP_LOG("Failed to set up IODMACommand");
        return false;
    }

    UInt64 offset = 0;
    for (uint32_t i = 0; i < kNumPages; i++) {
        IODMACommand::Segment64 seg {};
        UInt32 numSegs = 1;
        if (dmaCmd->gen64IOVMSegments(&offset, &seg, &numSegs) != kIOReturnSuccess || numSegs != 1) {
            ACP_LOG("gen64IOVMSegments failed at page %u", i);
            return false;
        }
        pagePhys[i] = seg.fIOVMAddr;
    }
    acpDev->publishTelemetry("AcpDmic_DmaPhys0", pagePhys[0]);
    return true;
}

void AmdAcpDmicEngine::teardownDma() {
    if (dmaCmd) {
        dmaCmd->complete();
        dmaCmd->clearMemoryDescriptor();
        OSSafeReleaseNULL(dmaCmd);
    }
    if (dmaBuf) {
        dmaBuf->complete(kIODirectionIn);
        OSSafeReleaseNULL(dmaBuf);
    }
    ringVirt = nullptr;
}

bool AmdAcpDmicEngine::initHardware(IOService *provider) {
    if (!IOAudioEngine::initHardware(provider)) return false;
    if (!setupDmaAndPte()) return false;

    setDescription("AMD ACP 6.0 Internal DMIC");

    IOAudioSampleRate initialRate {};
    initialRate.whole = kSampleRate;
    initialRate.fraction = 0;
    setSampleRate(&initialRate);
    setNumSampleFramesPerBuffer(kNumSampleFrames);
    setSampleOffset(128);

    IOAudioStream *inStream = new IOAudioStream;
    if (!inStream) return false;
    if (!inStream->initWithAudioEngine(this, kIOAudioStreamDirectionInput, 1, "Internal Microphone")) {
        inStream->release();
        return false;
    }

    IOAudioStreamFormat fmt {};
    fmt.fNumChannels       = kChannels;
    fmt.fSampleFormat      = kIOAudioStreamSampleFormatLinearPCM;
    fmt.fNumericRepresentation = kIOAudioStreamNumericRepresentationSignedInt;
    fmt.fBitDepth          = 32;
    fmt.fBitWidth          = 32;
    fmt.fAlignment         = kIOAudioStreamAlignmentLowByte;
    fmt.fByteOrder         = kIOAudioStreamByteOrderLittleEndian;
    fmt.fIsMixable         = true;
    fmt.fDriverTag         = 0;

    inStream->setSampleBuffer(ringVirt, kRingSizeBytes);
    inStream->addAvailableFormat(&fmt, &initialRate, &initialRate);
    inStream->setFormat(&fmt);
    addAudioStream(inStream);
    inStream->release();

    pollTimer = IOTimerEventSource::timerEventSource(this, pollTimerFired);
    if (!pollTimer || getWorkLoop()->addEventSource(pollTimer) != kIOReturnSuccess) {
        ACP_LOG("Failed to add poll timer");
        return false;
    }

    return true;
}

void AmdAcpDmicEngine::stop(IOService *provider) {
    if (running) performAudioEngineStop();
    if (pollTimer && getWorkLoop()) {
        pollTimer->cancelTimeout();
        getWorkLoop()->removeEventSource(pollTimer);
    }
    IOAudioEngine::stop(provider);
}

IOReturn AmdAcpDmicEngine::performAudioEngineStart() {
    if (!acpDev || !ringVirt) return kIOReturnNotReady;
    bzero(ringVirt, kRingSizeBytes);

    // 1. Program ATU Group 1 PTEs into ACP Scratch SRAM
    acpDev->mmioWrite(ACPAXI2AXI_ATU_BASE_ADDR_GRP_1, ACP_SRAM_PTE_OFFSET | (1u << 31));
    acpDev->mmioWrite(ACPAXI2AXI_ATU_PAGE_SIZE_GRP_1, PAGE_SIZE_4K_ENABLE);
    uint32_t pteOff = PDM_PTE_OFFSET;
    for (uint32_t i = 0; i < kNumPages; i++) {
        uint32_t low  = static_cast<uint32_t>(pagePhys[i] & 0xFFFFFFFFu);
        uint32_t high = static_cast<uint32_t>((pagePhys[i] >> 32) & 0xFFFFFFFFu) | (1u << 31);
        acpDev->mmioWrite(ACP_SCRATCH_REG_0 + pteOff,     low);
        acpDev->mmioWrite(ACP_SCRATCH_REG_0 + pteOff + 4, high);
        pteOff += 8;
    }

    // 2. Program WOV PDM Ring Buffer & ATU flush
    acpDev->mmioWrite(ACP_WOV_RX_RINGBUFADDR, ACP_MEM_WINDOW_START);
    acpDev->mmioWrite(ACP_WOV_RX_RINGBUFSIZE, kRingSizeBytes);
    acpDev->mmioWrite(ACP_WOV_RX_INTR_WATERMARK_SIZE, kWatermarkBytes);
    acpDev->mmioWrite(ACPAXI2AXI_ATU_CTRL, 0x01);

    // 3. Configure PDM format: 2 channels, decimation=2 (48 kHz), clock + max hardware gain
    acpDev->mmioWrite(ACP_WOV_PDM_NO_OF_CHANNELS, ACP_PDM_CHANNELS_2CH);
    acpDev->mmioWrite(ACP_WOV_PDM_DECIMATION_FACTOR, ACP_PDM_DECIMATION_FACTOR_48K);
    acpDev->mmioWrite(ACP_WOV_CLK_CTRL, ACP_PDM_CLK_FREQ_MASK);
    uint32_t misc = acpDev->mmioRead(ACP_WOV_MISC_CTRL);
    misc = (misc & ~ACP_WOV_GAIN_MASK) | ACP_WOV_GAIN_MASK; // pdm_gain = 3 (max)
    acpDev->mmioWrite(ACP_WOV_MISC_CTRL, misc);

    // 4. Enable PDM & PDM DMA
    acpDev->mmioWrite(ACP_WOV_PDM_ENABLE, ACP_PDM_ENABLE);
    acpDev->mmioWrite(ACP_WOV_PDM_DMA_ENABLE, ACP_PDM_ENABLE);

    uint32_t dmaStat = 0;
    for (int i = 0; i < 500; i++) {
        dmaStat = acpDev->mmioRead(ACP_WOV_PDM_DMA_ENABLE);
        if (dmaStat & ACP_PDM_DMA_EN_STATUS) break;
        IODelay(10);
    }

    lastLinkPos   = 0;
    wrapCount     = 0;
    nonZeroFrames = 0;
    peakSample    = 0;
    running       = true;

    acpDev->publishTelemetry("AcpDmic_PdmEnable", acpDev->mmioRead(ACP_WOV_PDM_ENABLE));
    acpDev->publishTelemetry("AcpDmic_DmaEnable", dmaStat);
    acpDev->publishTelemetry("AcpDmic_ErrStat",   acpDev->mmioRead(ACP_WOV_ERROR_STATUS));

    takeTimeStamp(false);
    if (pollTimer) pollTimer->setTimeoutMS(10);

    ACP_LOG("PDM DMA started (dmaStat=0x%x)", dmaStat);
    return kIOReturnSuccess;
}

IOReturn AmdAcpDmicEngine::performAudioEngineStop() {
    running = false;
    if (pollTimer) pollTimer->cancelTimeout();

    if (acpDev) {
        uint32_t dmaEn = acpDev->mmioRead(ACP_WOV_PDM_DMA_ENABLE);
        if (dmaEn & ACP_PDM_ENABLE) {
            acpDev->mmioWrite(ACP_WOV_PDM_DMA_ENABLE, ACP_PDM_DISABLE);
            for (int i = 0; i < 500; i++) {
                if ((acpDev->mmioRead(ACP_WOV_PDM_DMA_ENABLE) & ACP_PDM_DMA_EN_STATUS) == 0) break;
                IODelay(10);
            }
        }
        if (acpDev->mmioRead(ACP_WOV_PDM_ENABLE) & ACP_PDM_ENABLE) {
            acpDev->mmioWrite(ACP_WOV_PDM_ENABLE, ACP_PDM_DISABLE);
        }
        acpDev->mmioWrite(ACP_WOV_PDM_FIFO_FLUSH, 0x01);

        acpDev->publishTelemetry("AcpDmic_LastLinkPos", lastLinkPos);
        acpDev->publishTelemetry("AcpDmic_WrapCount",   wrapCount);
        acpDev->publishTelemetry("AcpDmic_NonZeroFrames", nonZeroFrames);
        acpDev->publishTelemetry("AcpDmic_PeakSample",  static_cast<uint64_t>(peakSample));
    }

    ACP_LOG("PDM DMA stopped (wraps=%u nonZero=%u peak=%d)", wrapCount, nonZeroFrames, peakSample);
    return kIOReturnSuccess;
}

void AmdAcpDmicEngine::pollTimerFired(OSObject *owner, IOTimerEventSource *) {
    auto *self = OSDynamicCast(AmdAcpDmicEngine, owner);
    if (self) self->handlePollTimer();
}

void AmdAcpDmicEngine::handlePollTimer() {
    if (!running || !acpDev) return;

    uint32_t pos = acpDev->mmioRead(ACP_WOV_RX_LINKPOSITIONCNTR);
    if (pos >= kRingSizeBytes) pos %= kRingSizeBytes;
    if (pos < lastLinkPos) {
        wrapCount++;
        takeTimeStamp(true);
    }
    lastLinkPos = pos;

    uint64_t linHi = acpDev->mmioRead(ACP_WOV_RX_LINEARPOSITIONCNTR_HI);
    uint64_t linLo = acpDev->mmioRead(ACP_WOV_RX_LINEARPOSITIONCNTR_LO);
    acpDev->publishTelemetry("AcpDmic_LinkPos",   pos);
    acpDev->publishTelemetry("AcpDmic_LinearPos", (linHi << 32) | linLo);
    acpDev->publishTelemetry("AcpDmic_WrapCount", wrapCount);

    if (ringVirt) {
        int32_t rpk = 0;
        uint32_t rnz = 0;
        for (uint32_t i = 0; i < 256; i++) {
            int32_t v = ringVirt[i];
            if (v != 0) {
                rnz++;
                int32_t ab = (v < 0 && v != INT32_MIN) ? -v : v;
                if (ab > rpk) rpk = ab;
            }
        }
        if (rnz > 0) {
            acpDev->publishTelemetry("AcpDmic_RawNonZero", rnz);
            acpDev->publishTelemetry("AcpDmic_RawPeak", static_cast<uint64_t>(rpk));
            acpDev->publishTelemetry("AcpDmic_RawSample0", static_cast<uint32_t>(ringVirt[0]));
            acpDev->publishTelemetry("AcpDmic_RawSample1", static_cast<uint32_t>(ringVirt[1]));
        }
    }

    if (pollTimer) pollTimer->setTimeoutMS(10);
}

UInt32 AmdAcpDmicEngine::getCurrentSampleFrame() {
    if (!running || !acpDev) return 0;
    uint32_t pos = acpDev->mmioRead(ACP_WOV_RX_LINKPOSITIONCNTR);
    return (pos % kRingSizeBytes) / kFrameSizeBytes;
}

IOReturn AmdAcpDmicEngine::performFormatChange(IOAudioStream *,
                                               const IOAudioStreamFormat *,
                                               const IOAudioSampleRate *) {
    return kIOReturnSuccess;
}

IOReturn AmdAcpDmicEngine::clipOutputSamples(const void *, void *, UInt32, UInt32,
                                             const IOAudioStreamFormat *, IOAudioStream *) {
    return kIOReturnSuccess;
}

IOReturn AmdAcpDmicEngine::convertInputSamples(const void *sampleBuf, void *destBuf,
                                               UInt32 firstSampleFrame, UInt32 numSampleFrames,
                                               const IOAudioStreamFormat *streamFormat,
                                               IOAudioStream *) {
    const int32_t *src = reinterpret_cast<const int32_t *>(sampleBuf) + (firstSampleFrame * streamFormat->fNumChannels);
    float *dst = reinterpret_cast<float *>(destBuf);
    const uint32_t totalSamples = numSampleFrames * streamFormat->fNumChannels;

    if (muted || gainPercent == 0) {
        bzero(dst, totalSamples * sizeof(float));
        return kIOReturnSuccess;
    }

    constexpr float kScale = 1.0f / 2147483648.0f;
    const float g = (static_cast<float>(gainPercent) / 50.0f) * kScale;
    uint32_t nz = 0;
    int32_t pk = peakSample;

    for (uint32_t i = 0; i < totalSamples; i++) {
        int32_t s = src[i];
        if (s != 0) {
            nz++;
            int32_t ab = (s < 0 && s != INT32_MIN) ? -s : s;
            if (ab > pk) pk = ab;
        }
        float v = static_cast<float>(s) * g;
        if (v >  1.0f) v =  1.0f;
        if (v < -1.0f) v = -1.0f;
        dst[i] = v;
    }
    nonZeroFrames += nz;
    peakSample = pk;
    return kIOReturnSuccess;
}
