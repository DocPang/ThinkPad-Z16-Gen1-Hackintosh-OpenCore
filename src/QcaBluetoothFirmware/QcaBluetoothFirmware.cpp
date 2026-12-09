/*
 * QcaBluetoothFirmware.kext — Qualcomm WCN6855 2.1 (0x10ab:0x9309) USB Bluetooth
 * rampatch + NVM firmware uploader for macOS.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/usb/IOUSBHostDevice.h>
#include <IOKit/usb/IOUSBHostInterface.h>
#include <IOKit/usb/IOUSBHostPipe.h>
#include <libkern/c++/OSIterator.h>

extern "C" {
extern const uint8_t qca_rampatch_00130201_start[];
extern const uint8_t qca_rampatch_00130201_end[];
extern const uint8_t qca_nvm_00130201_gf_start[];
extern const uint8_t qca_nvm_00130201_gf_end[];
extern const uint8_t qca_nvm_00130201_start[];
extern const uint8_t qca_nvm_00130201_end[];
}

#define QCA_DFU_PACKET_LEN          4096U
#define QCA_GET_TARGET_VERSION      0x09U
#define QCA_CHECK_STATUS            0x05U
#define QCA_DFU_DOWNLOAD            0x01U
#define QCA_SYSCFG_UPDATED          0x40U
#define QCA_PATCH_UPDATED           0x80U
#define QCA_DFU_TIMEOUT_MS          3000U
#define QCA_BT_RESET_WAIT_MS        100U
#define WCN6855_2_1_ROM_VERSION     0x00130201U
#define WCN6855_2_1_RAM_VERSION_GF  0x400c1211U

struct __attribute__((packed)) QcaVersion {
    uint32_t rom_version;
    uint32_t patch_version;
    uint32_t ram_version;
    uint8_t  chip_id;
    uint8_t  platform_id;
    uint16_t flag;
    uint8_t  reserved[4];
};

class QcaBluetoothFirmware : public IOService {
    OSDeclareDefaultStructors(QcaBluetoothFirmware)

public:
    bool start(IOService *provider) override;

private:
    IOReturn vendorIn(IOUSBHostDevice *dev, uint8_t request, void *buf, uint16_t len);
    IOReturn downloadFw(IOUSBHostDevice *dev, IOUSBHostPipe *pipe,
                        const uint8_t *data, size_t total, size_t hdrSize);
};

OSDefineMetaClassAndStructors(QcaBluetoothFirmware, IOService)

IOReturn QcaBluetoothFirmware::vendorIn(IOUSBHostDevice *dev, uint8_t request, void *buf, uint16_t len) {
    StandardUSB::DeviceRequest req = {};
    req.bmRequestType = 0xC0; // Vendor | Device | IN
    req.bRequest = request;
    req.wValue = 0;
    req.wIndex = 0;
    req.wLength = len;
    uint32_t xferred = 0;
    IOReturn ret = dev->deviceRequest(this, req, buf, xferred, QCA_DFU_TIMEOUT_MS);
    if (ret != kIOReturnSuccess || xferred < len) {
        IOLog("QcaBT: vendorIn(0x%02x) ret=0x%x xferred=%u/%u\n", request, ret, xferred, len);
        return ret != kIOReturnSuccess ? ret : kIOReturnUnderrun;
    }
    return kIOReturnSuccess;
}

IOReturn QcaBluetoothFirmware::downloadFw(IOUSBHostDevice *dev, IOUSBHostPipe *pipe,
                                          const uint8_t *data, size_t total, size_t hdrSize) {
    if (!data || total == 0)
        return kIOReturnBadArgument;

    size_t size = total < hdrSize ? total : hdrSize;
    uint8_t hdrBuf[64];
    if (size > sizeof(hdrBuf))
        return kIOReturnBadArgument;
    memcpy(hdrBuf, data, size);

    StandardUSB::DeviceRequest req = {};
    req.bmRequestType = 0x40; // Vendor | Device | OUT
    req.bRequest = QCA_DFU_DOWNLOAD;
    req.wValue = 0;
    req.wIndex = 0;
    req.wLength = static_cast<uint16_t>(size);
    uint32_t xferred = 0;
    IOReturn ret = dev->deviceRequest(this, req, hdrBuf, xferred, QCA_DFU_TIMEOUT_MS);
    if (ret != kIOReturnSuccess) {
        IOLog("QcaBT: DFU header failed ret=0x%x\n", ret);
        return ret;
    }

    IOSleep(20); // EP2 switch from ACL to DFU

    IOBufferMemoryDescriptor *mem = IOBufferMemoryDescriptor::withCapacity(QCA_DFU_PACKET_LEN, kIODirectionOut);
    if (!mem)
        return kIOReturnNoMemory;

    size_t sent = size;
    while (sent < total) {
        uint32_t chunk = static_cast<uint32_t>((total - sent) > QCA_DFU_PACKET_LEN ? QCA_DFU_PACKET_LEN : (total - sent));
        memcpy(mem->getBytesNoCopy(), data + sent, chunk);
        uint32_t actual = 0;
        ret = pipe->io(mem, chunk, actual, QCA_DFU_TIMEOUT_MS);
        if (ret != kIOReturnSuccess || actual != chunk) {
            IOLog("QcaBT: DFU bulk failed at %zu/%zu ret=0x%x actual=%u\n", sent, total, ret, actual);
            mem->release();
            return ret != kIOReturnSuccess ? ret : kIOReturnUnderrun;
        }
        sent += chunk;
    }

    mem->release();
    return kIOReturnSuccess;
}

bool QcaBluetoothFirmware::start(IOService *provider) {
    if (!IOService::start(provider))
        return false;

    IOUSBHostDevice *dev = OSDynamicCast(IOUSBHostDevice, provider);
    if (!dev) {
        IOLog("QcaBT: provider is not IOUSBHostDevice\n");
        return false;
    }

    if (!dev->open(this)) {
        IOLog("QcaBT: failed to open IOUSBHostDevice\n");
        return false;
    }

    IOReturn ret = dev->setConfiguration(1, false);
    if (ret != kIOReturnSuccess) {
        IOLog("QcaBT: setConfiguration(1, false) failed ret=0x%x\n", ret);
        dev->close(this);
        return false;
    }

    QcaVersion ver = {};
    uint8_t status = 0;
    if (vendorIn(dev, QCA_GET_TARGET_VERSION, &ver, 16) != kIOReturnSuccess ||
        vendorIn(dev, QCA_CHECK_STATUS, &status, 1) != kIOReturnSuccess) {
        dev->close(this);
        return false;
    }

    IOLog("QcaBT: probe rom=0x%08x patch=0x%08x ram=0x%08x status=0x%02x\n",
          ver.rom_version, ver.patch_version, ver.ram_version, status);

    if (ver.rom_version != WCN6855_2_1_ROM_VERSION) {
        IOLog("QcaBT: unsupported rom 0x%08x\n", ver.rom_version);
        dev->close(this);
        return false;
    }

    if ((status & (QCA_PATCH_UPDATED | QCA_SYSCFG_UPDATED)) == (QCA_PATCH_UPDATED | QCA_SYSCFG_UPDATED)) {
        IOLog("QcaBT: firmware already active (status=0x%02x)\n", status);
        dev->close(this);
        return false;
    }

    // Locate Interface 0 and Bulk OUT EP 0x02
    IOUSBHostInterface *intf = nullptr;
    OSIterator *iter = dev->getChildIterator(gIOServicePlane);
    if (iter) {
        OSObject *obj = nullptr;
        while ((obj = iter->getNextObject()) != nullptr) {
            IOUSBHostInterface *cand = OSDynamicCast(IOUSBHostInterface, obj);
            if (cand && cand->getInterfaceDescriptor() &&
                cand->getInterfaceDescriptor()->bInterfaceNumber == 0) {
                intf = cand;
                intf->retain();
                break;
            }
        }
        iter->release();
    }

    if (!intf) {
        IOLog("QcaBT: Interface 0 not found\n");
        dev->close(this);
        return false;
    }

    if (!intf->open(this)) {
        IOLog("QcaBT: failed to open Interface 0\n");
        intf->release();
        dev->close(this);
        return false;
    }

    IOUSBHostPipe *bulkOut = intf->copyPipe(0x02);
    if (!bulkOut) {
        IOLog("QcaBT: Bulk OUT EP 0x02 not found\n");
        intf->close(this);
        intf->release();
        dev->close(this);
        return false;
    }

    if (!(status & QCA_PATCH_UPDATED)) {
        size_t rpLen = static_cast<size_t>(qca_rampatch_00130201_end - qca_rampatch_00130201_start);
        IOLog("QcaBT: uploading rampatch (%zu bytes)\n", rpLen);
        ret = downloadFw(dev, bulkOut, qca_rampatch_00130201_start, rpLen, 40);
        if (ret != kIOReturnSuccess)
            goto cleanup;
    }

    memset(&ver, 0, sizeof(ver));
    if (vendorIn(dev, QCA_GET_TARGET_VERSION, &ver, 16) != kIOReturnSuccess ||
        vendorIn(dev, QCA_CHECK_STATUS, &status, 1) != kIOReturnSuccess)
        goto cleanup;

    if (!(status & QCA_SYSCFG_UPDATED)) {
        const uint8_t *nvmStart = (ver.ram_version == WCN6855_2_1_RAM_VERSION_GF)
            ? qca_nvm_00130201_gf_start : qca_nvm_00130201_start;
        const uint8_t *nvmEnd = (ver.ram_version == WCN6855_2_1_RAM_VERSION_GF)
            ? qca_nvm_00130201_gf_end : qca_nvm_00130201_end;
        size_t nvmLen = static_cast<size_t>(nvmEnd - nvmStart);
        IOLog("QcaBT: uploading NVM (%s, %zu bytes)\n",
              (ver.ram_version == WCN6855_2_1_RAM_VERSION_GF) ? "gf" : "std", nvmLen);
        ret = downloadFw(dev, bulkOut, nvmStart, nvmLen, 4);
        if (ret != kIOReturnSuccess)
            goto cleanup;
        IOSleep(QCA_BT_RESET_WAIT_MS);
    }

    memset(&ver, 0, sizeof(ver));
    vendorIn(dev, QCA_GET_TARGET_VERSION, &ver, 16);
    vendorIn(dev, QCA_CHECK_STATUS, &status, 1);
    IOLog("QcaBT: READY rom=0x%08x patch=0x%08x ram=0x%08x status=0x%02x\n",
          ver.rom_version, ver.patch_version, ver.ram_version, status);

cleanup:
    bulkOut->release();
    intf->close(this);
    intf->release();
    dev->close(this);

    // Return false so IOKit hands IOUSBHostDevice off to bluetoothd / Apple USB BT stack!
    return false;
}
