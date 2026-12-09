# ThinkPad Z16 Gen 1 — macOS Tahoe 26.7.3 Hackintosh

[简体中文](README.md) | **English**

**Dual GPU (Radeon 680M 4K OLED + RX 6500M Metal 3) · Native WCN6855 Wi-Fi/BT · Scratch-Built AMD ACP 6.0 Mic · 100% Sealed `/System`**

- **macOS**: Tahoe 26.7.3 (Build `25G342`) · **Bootloader**: OpenCore 1.0.8 · **Platform**: AMD Ryzen 6000 (Rembrandt)
- **Quick Links**: [人类从零入门指南 (`INSTALL_GUIDE.md`)](INSTALL_GUIDE.md) · [AI 助手操作手册 (`AI_GUIDE.md`)](AI_GUIDE.md) · [许可证与上游致谢 (`NOTICE.md`)](NOTICE.md)

> **Security Notice**: `EFI/OC/config.plist` in this repository has sanitized placeholder SMBIOS values (`MacBookPro16,2`). Before booting or signing into iCloud, generate your own `MLB`, `SystemSerialNumber`, `SystemUUID`, and `ROM` under `PlatformInfo -> Generic` using [GenSMBIOS](https://github.com/corpnewt/GenSMBIOS), then verify with `ocvalidate`.

> **AI-Assisted Setup Recommended**: Hand [`AI_GUIDE.md`](AI_GUIDE.md) directly to Claude, Gemini, Codex, or Cursor over SSH so it follows all hardware guardrails and avoids proven dead ends.

---

## Hardware Status Matrix

Developed and validated on **Lenovo ThinkPad Z16 Gen 1 (`21D4FVT001`)** running **macOS Tahoe 26.7.3 (Build `25G342`)** with **OpenCore 1.0.8** (compatible with retail Z16 Gen 1 models — see [Hardware Variant Compatibility](#hardware-variant-compatibility)).

| Component | Hardware / PCI / ACPI ID | Status | Driver / Solution |
| --- | --- | :---: | --- |
| **CPU** | AMD Eng Sample `100-000000544-40_Y` (Zen 3+ Rembrandt 8C/16T; retail equiv: Ryzen 7 PRO 6850H) | ✅ | `AMDRyzenCPUPowerManagement` (`-amdcppcactive`) + `ForgedInvariant` + `SSDT-PLUG-ALT.aml` |
| **iGPU (Primary Display)** | AMD Radeon 680M (`1002:1681`, RDNA2 12 CU) | ✅ | `RembrandtGPU-opt8.kext` + `RBAMDFramebuffer.kext` (v0.1.2): Metal 3, 4K HiDPI (`3840×2400` / UI `1920×1200` @ 60 Hz), 4096 MB GART, SMU13 400–2200 MHz + GFXOFF |
| **dGPU (Compute / Render)** | AMD Radeon RX 6500M (`1002:743f`, Navi 24, 4 GB GDDR6) | ✅ | **`Navi24GPU-v0150.kext`** *(from scratch)*: headless Metal 3 compute/render accelerator (FCP, Resolve, Blender, Metal ML) |
| **4K OLED Brightness** | 16" 4K OLED (`LEN4146`, 11-bit eDP AUX) | ✅ | `RBAMDFramebuffer.kext` (v0.1.2): native VESA eDP 1.4b AUX DPCD (`0x720..0x727`) auto-probing exact 11-bit (`0..2047`) linear brightness |
| **Wi-Fi 6** | Qualcomm FastConnect 6900 / WCN6855 (`17cb:1103`) | ✅ | `QwzWifi-qwx19b.kext` + `QwzAirport-fix4.kext` (v0.3.18): native 802.11ax Wi-Fi with driver-level boot auto-on (`-qwzon`) |
| **Bluetooth** | Qualcomm WCN6855 2.1 (`10ab:9309`, ROM `0x00130201`) | ✅ | **`QcaBluetoothFirmware.kext`** *(from scratch)* + `BlueToolFixup-v3.kext` (LE Random Address `STATUS 718` fix) |
| **Speakers & 3.5mm Jack** | Realtek ALC287 + 4× Cirrus Logic CS35L41 (`CSC3551`) | ✅ | `AppleALC` (`alcid=11`) + `SimpleHDA.kext` + `CirrusAudioFixup-warm4.kext` (I2C reset retry) |
| **Internal Microphone** | AMD ACP 6.0 PDM DMIC (`1022:15e2 rev 0x60`) | ✅ | **`AmdAcpDmic.kext` (v0.1.1)** *(from scratch, in `/Library/Extensions`)*: native `IOAudioDevice` capturing live PDM audio |
| **Touchpad & TrackPoint** | ELAN ForcePad (`ELAN06A1`) + PS/2 TrackPoint (`LEN030D`) | ✅ | `VoodooI2C` (native GPIO IRQ on `TPD0`) + `VoodooI2CHID-elan-fast-v5.kext` + `VoodooPS2Controller` |
| **Touchscreen** | Wacom I2C (`WACF2200`, `TPNL`) | ⚠️ | Working via `VoodooI2CHID-elan-fast-v5.kext` (polling mode; idle `I2CB` IRQ tuning ongoing) |
| **Webcam** | SunplusIT RGB (`04F2:B768`) | ✅ | Native UVC via `USBToolBox` + `UTBDefault` + `SSDT-USB-RHUB.aml` *(IR camera unsupported)* |
| **Battery & EC Sensors** | ThinkPad 16-bit EC (`EC0`) | ✅ | `VirtualSMC` + `ECEnabler` + `SMCBatteryManager` + `SMCProcessorAMD` + `ReYogaSMC` (v2.2.1) + `SSDT-ThinkPad.aml` |
| **Boot Power & Thermal** | AMD Rembrandt MP1 SMU + ThinkPad EC Fan | ✅ | **`Z16BootCap.efi`** + **`Z16BootUnlock.kext`** (35W / 80°C boot cap -> 45s auto-unlock) + `SSDT-FAN-LVL5.aml` |
| **USB-C / USB 3.2 & PD** | 5× AMD xHCI (`XHC0..XHC4`) | ✅ | USB 3.2 data & USB-PD charging work on all ports |
| **External Displays / USB4** | USB-C DP Alt Mode / HDMI Dock / `NHI0..1` | ❌ | Hardware `HPD4` detected, but `RBAMDFramebuffer` drives internal eDP Pipe 0 only (use DisplayLink dock for 4K60 external display) |
| **Fingerprint / AirDrop** | Goodix (`27C6:658C`) / AWDL | ❌ | Unsupported on macOS |

---

## Engineering Highlights

1. **Dual-GPU Bringup (`Radeon 680M` + `RX 6500M`)**
   - **680M iGPU**: Built on [FranciumOS-org/Radeonized](https://github.com/FranciumOS-org/Radeonized) with native VESA eDP 1.4b AUX DPCD 11-bit (`0..2047`) linear OLED brightness, `-rbgpuwarmreset` early SMU13 Mode2 recovery, `opt8` lock-free `free()` hotpath, 4096 MB GART working set, and SMU13 dynamic frequency + `GFXOFF` power gating.
   - **RX 6500M dGPU (`Navi24GPU-v0150.kext`)**: Written from scratch to bring up the headless MUXless Navi 24 (Beige Goby) as a Metal 3 compute/render card via Lilu hooks on `AMDRadeonX6810HWLibs` & `AMDRadeonX6000` (single-SDMA remap, Navi 24 PSP/SMU/PPTable adaptation, SMU Mode 1 Reset warm-reboot recovery, and VMPT fence deadlock fix).
2. **Scratch-Built AMD ACP 6.0 Internal Microphone (`AmdAcpDmic.kext v0.1.1`)**
   - Native `IOAudioDevice` / `IOAudioEngine` for AMD Yellow Carp / Rembrandt ACP 6.0 (`1022:15e2 rev 0x60`) PDM DMIC, installed in `/Library/Extensions` with zero changes to `/System`.
3. **Native Qualcomm WCN6855 Wi-Fi & Bluetooth**
   - Ported [f0xeri/qwz-macos](https://github.com/f0xeri/qwz-macos) from WCN7850 to **WCN6855 (`17cb:1103`)** with `qwx19b` join/MAC state fixes and `fix4` driver-level boot auto-on Wi-Fi (`-qwzon`).
   - Paired with scratch-built `QcaBluetoothFirmware.kext` (USB DFU loader) and patched `BlueToolFixup-v3.kext` (injects Static Random Address `0x2005` before BLE scan to fix `STATUS 718`).
4. **Four-Speaker Audio on macOS Tahoe 26+**
   - Combines `AppleALC` (`alcid=11`), [laobamac/SimpleHDA](https://github.com/laobamac/SimpleHDA) (restores native AppleHDA stack without touching `/System`), and customized `CirrusAudioFixup-warm4.kext` (I2C amp reset retry + `CirrusReinit`).
5. **Pure-EFI Boot Thermal Protection (`Z16BootCap.efi` + `Z16BootUnlock.kext`)**
   - Prevents 55W / 96–100°C verbose-boot thermal spikes by clamping AMD Rembrandt MP1 SMU to **35W / 80°C** inside OpenCore before kernel handoff, then automatically unlocking to **45W / 54W / 95°C** 45 seconds into macOS.

---

## Repository Layout

```text
.
├── README.md                     # Project overview, hardware matrix & upstream credits
├── INSTALL_GUIDE.md              # Step-by-step zero-to-desktop guide (for humans)
├── AI_GUIDE.md                   # Operating guardrails & triage playbook (for AI agents)
├── NOTICE.md                     # Consolidated third-party licenses & legal notices
├── QUALCOMM_FIRMWARE_NOTICE.txt  # Required Qualcomm linux-firmware redistribution notice
├── EFI/                          # Validated OpenCore 1.0.8 EFI (sanitized config.plist)
├── LE_Kexts/                     # Post-install /Library/Extensions kexts (RBAMDFramebuffer + AmdAcpDmic)
└── src/                          # Source code for original & custom modules + ACPI SSDTs
    ├── AmdAcpDmic/
    ├── Navi24GPU/
    ├── QcaBluetoothFirmware/
    ├── BlueToolFixup-v3/
    ├── Z16BootPower/
    └── acpi/
```

### Quick Install Summary
*(For full BIOS, dual-boot partitioning, Online Recovery, and SSH/AI troubleshooting instructions, read [`INSTALL_GUIDE.md`](INSTALL_GUIDE.md).)*

1. Copy `EFI/` to your FAT32 USB installer ESP and generate unique **`MacBookPro16,2`** SMBIOS values (`MLB`, `SystemSerialNumber`, `SystemUUID`, `ROM`) in `EFI/OC/config.plist`.
2. Apply any [variant adjustments](#hardware-variant-compatibility) below and validate with `ocvalidate` (**0 issues**).
3. Install macOS Tahoe 26.7.3 via OpenCore Online Recovery (`macrecovery.py`).
4. Once on the desktop, install the two `/Library/Extensions/` kexts (keeps `/System` 100% sealed):
   ```bash
   sudo cp -R LE_Kexts/RBAMDFramebuffer.kext LE_Kexts/AmdAcpDmic.kext /Library/Extensions/
   sudo chown -R root:wheel /Library/Extensions/RBAMDFramebuffer.kext /Library/Extensions/AmdAcpDmic.kext
   sudo chmod -R 755 /Library/Extensions/RBAMDFramebuffer.kext /Library/Extensions/AmdAcpDmic.kext
   sudo kmutil install --update-all --check-rebuild
   ```
   Approve the system extensions in **System Settings -> Privacy & Security** and reboot.

---

## Hardware Variant Compatibility

| Variant | Compatible? | Required Adjustments |
| --- | :---: | --- |
| **Retail Z16 Gen 1 (Ryzen 7 PRO 6850H / Ryzen 9 PRO 6950H, 8C/16T)** | ✅ Direct | Generate unique SMBIOS. If a retail BIOS conflicts with `Z16BootCap.efi`, disable it under `UEFI -> Drivers`. |
| **Retail Z16 Gen 1 (Ryzen 5 PRO 6650H, 6C/12T)** | ✅ Config Edit | Change the 3 `Force cpuid_cores_per_package` kernel patches from **8 cores (`08`)** to **6 cores (`06`)**; optionally trim `SSDT-PLUG-ALT.aml` to 12 threads (`0x00..0x0B`). |
| **16 GB RAM Models** | ✅ Tweak | Lower `rbgpuworkingsetmb=4096` -> **`rbgpuworkingsetmb=2048`** (or `1536`) in `boot-args`. |
| **iGPU-Only (No RX 6500M)** | ✅ Simpler | Set `Navi24GPU-v0150.kext` -> `Enabled = false` in `Kernel -> Add`. |
| **Non-Touchscreen Models** | ✅ Lower Power | Keep `VoodooI2C` & `VoodooI2CHID` enabled (needed for the ELAN ForcePad `TPD0`). |
| **1920×1200 (FHD+) IPS Non-OLED** | ⚠️ Minor Caveat | Optionally remove `-rbgpufbhidpi`. Backlight control may differ from 4K OLED eDP AUX DPCD and requires testing. |
| **Intel Laptops (i5/i7)** | ❌ No | Strictly AMD Ryzen 6000 (Rembrandt) only. |
| **Other AMD Ryzen 6000 Laptops** | ⚠️ Partial Reference | Do not copy full EFI; strip ThinkPad-specific SSDTs/kexts (`SSDT-FAN-LVL5`, `SSDT-ThinkPad`, `ReYogaSMC`, `CirrusAudioFixup`, `ECEnabler`, `alcid=11`). |

---

## Module-by-Module Upstream Attribution & Custom Changes

### A. Deeply Modified / Ported Upstream Modules

| Module | Upstream Source & Base | Key Modifications & Adaptations for Z16 |
| --- | --- | --- |
| **`RembrandtGPU-opt8.kext` + `RBAMDFramebuffer.kext` (v0.1.2)** | [FranciumOS-org/Radeonized](https://github.com/FranciumOS-org/Radeonized) (commit `6e659b4`) | Native VESA eDP 1.4b AUX DPCD (`0x720..0x727`/`0x734`) 11-bit (`0..2047`) linear OLED brightness; early warm-reboot SMU13 Mode2 reset (`-rbgpuwarmreset`); `opt8` lock-free `free()` hotpath & 4096 MB GART working set; runtime SMU13 clock/GFXOFF controls; HUBP refusal guards; VCN 3.1.1 diagnostic hooks. |
| **`QwzWifi-qwx19b.kext` + `QwzAirport-fix4.kext` (v0.3.18)** | [f0xeri/qwz-macos](https://github.com/f0xeri/qwz-macos) (GPL-2.0-only; based on [OpenBSD](https://github.com/openbsd/src) `qwz(4)`/`net80211`, [laobamac/itlwm](https://github.com/laobamac/itlwm), [OpenIntelWireless/itlwm](https://github.com/OpenIntelWireless/itlwm), [HeliPort](https://github.com/OpenIntelWireless/HeliPort), [linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git)) | Ported from WCN7850 (`17cb:1107`) to **WCN6855 / FastConnect 6900 (`17cb:1103`)** with WCN6855 firmware; `qwx19b` serialized join/MAC state transitions; `fix4` driver-level boot auto-on Wi-Fi (`-qwzon`), zero `LaunchDaemon` required. |
| **`BlueToolFixup-v3.kext`** | [acidanthera/BrcmPatchRAM](https://github.com/acidanthera/BrcmPatchRAM) (`BlueToolFixup` by Dhinak G, BSD-3-Clause) | Hooked `IOUSBHostDevice::deviceRequest` to inject a valid Static Random Address (`0x2005`) before `HCI_LE_Set_Scan_Parameters` (`0x200B`/`0x2041`), fixing Qualcomm WCN6855 `LE_Scan STATUS 718` on macOS Tahoe. |
| **`CirrusAudioFixup-warm4.kext`** | [hoaug-tran/CirrusAudioFixup](https://github.com/hoaug-tran/CirrusAudioFixup) | Enabled ThinkPad Z16 Gen 1 (`0x17AA22F2`) CS35L41 production support, I2C amp hardware-reset retry (`prepareBringUpRetry`), and runtime `CirrusReinit` trigger for warm-reboot recovery. |
| **`VoodooI2CHID-elan-fast-v5.kext` (v1.0.5)** | [hoaug-tran/VoodooI2C](https://github.com/hoaug-tran/VoodooI2C) (commit `1a1ae9a`, AMD fork of [VoodooI2C/VoodooI2C](https://github.com/VoodooI2C/VoodooI2C)) | Added `WACF2200` touchscreen profile and adaptive idle polling (`40ms`) while preserving native GPIO IRQ on `TPD0` (`ELAN06A1`). |

### B. Built-From-Scratch Modules (Original to This Project)

| Module | Function | Technical References |
| --- | --- | --- |
| **`Navi24GPU-v0150.kext`** | Headless Metal 3 compute/render driver for AMD Radeon RX 6500M (`1002:743f`, Navi 24 / Beige Goby) | [acidanthera/Lilu](https://github.com/acidanthera/Lilu) SDK, Linux `amdgpu` Navi 24 specs, `linux-firmware` (`beige_goby_*.bin`) |
| **`AmdAcpDmic.kext` (v0.1.1)** | Native `IOAudioDevice` / `IOAudioEngine` for AMD ACP 6.0 PDM internal microphone (`1022:15e2 rev 0x60`) | Linux kernel `sound/soc/amd/yc/` register definitions |
| **`QcaBluetoothFirmware.kext`** | USB DFU rampatch + NVM firmware uploader for Qualcomm WCN6855 2.1 (`10ab:9309`, ROM `0x00130201`) | Linux `drivers/bluetooth/btusb.c` QCA DFU protocol, `linux-firmware` (`qca/`) |
| **`Z16BootCap.efi` + `Z16BootUnlock.kext`** | Boot-time 35W / 80°C AMD Rembrandt MP1 SMU cap + 45s post-boot auto-unlock & runtime SMU control | [FlyGoat/RyzenAdj](https://github.com/FlyGoat/RyzenAdj) (Rembrandt MP1 SMU mailbox) |
| **Custom ACPI SSDTs** | `SSDT-PLUG-ALT`, `SSDT-EC`, `SSDT-USBX`, `SSDT-USB-RHUB`, `SSDT-FAN-LVL5`, `SSDT-ThinkPad` | Native ThinkPad Z16 Gen 1 ACPI DSDT/SSDT dumps |

### C. Unmodified Upstream Components

- **[Acidanthera](https://github.com/acidanthera)**: [OpenCorePkg](https://github.com/acidanthera/OpenCorePkg) (1.0.8), [Lilu](https://github.com/acidanthera/Lilu), [VirtualSMC](https://github.com/acidanthera/VirtualSMC) (`VirtualSMC`, `SMCBatteryManager`), [AppleALC](https://github.com/acidanthera/AppleALC), [NVMeFix](https://github.com/acidanthera/NVMeFix), [RestrictEvents](https://github.com/acidanthera/RestrictEvents), [VoodooPS2](https://github.com/acidanthera/VoodooPS2), [VoodooInput](https://github.com/acidanthera/VoodooInput)
- **[AMD-OSX/AMD_Vanilla](https://github.com/AMD-OSX/AMD_Vanilla)** · **[trulyspinach/SMCAMDProcessor](https://github.com/trulyspinach/SMCAMDProcessor)** (`AMDRyzenCPUPowerManagement`, `SMCProcessorAMD`) · **[ChefKissInc/ForgedInvariant](https://github.com/ChefKissInc/ForgedInvariant)** ([git.chefkiss.dev/AppleHax/ForgedInvariant](https://git.chefkiss.dev/AppleHax/ForgedInvariant))
- **[hoaug-tran/ReYogaSMC](https://github.com/hoaug-tran/ReYogaSMC)** (fork of [zhen-zen/YogaSMC](https://github.com/zhen-zen/YogaSMC)) · **[hoaug-tran/VoodooI2C](https://github.com/hoaug-tran/VoodooI2C)** & **[VoodooI2C/VoodooGPIO](https://github.com/VoodooI2C/VoodooGPIO)**
- **[1Revenger1/ECEnabler](https://github.com/1Revenger1/ECEnabler)** · **[laobamac/SimpleHDA](https://github.com/laobamac/SimpleHDA)** · **[USBToolBox](https://github.com/USBToolBox/tool)** · **AppleMCEReporterDisabler** (XLNC / Dortania)

---

## Required Third-Party Notices

Full license details are in [`NOTICE.md`](NOTICE.md) and [`QUALCOMM_FIRMWARE_NOTICE.txt`](QUALCOMM_FIRMWARE_NOTICE.txt):

- **QwzWifi / OpenBSD BSD-4-Clause Acknowledgements**:
  - *This product includes software developed by Jonathan Stone and Jason R. Thorpe for the NetBSD Project.*
  - *This product includes software developed by Charles Hannum.*
- **Firmware Redistribution**: Embedded Qualcomm (`WCN6855` Wi-Fi/BT) and AMD (`beige_goby_*`) firmware blobs originate from [linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git) and remain subject to their respective upstream redistribution licenses.

## Supported Hardware IDs & Keywords

`ThinkPad Z16 Gen 1 Hackintosh` · `ThinkPad Z16 黑苹果` · `macOS Tahoe 26` · `OpenCore 1.0.8` · `AMD Ryzen 6000 Rembrandt` · `Ryzen 7 PRO 6850H` · `Ryzen 9 PRO 6950H` · `Ryzen 5 PRO 6650H` · `Radeon 680M (1002:1681)` · `RX 6500M / Navi 24 / Beige Goby (1002:743f)` · `Qualcomm FastConnect 6900 / WCN6855 (17cb:1103, 10ab:9309)` · `AMD ACP 6.0 PDM DMIC (1022:15e2)` · `Cirrus Logic CS35L41 (CSC3551, 17AA:22F2)` · `Realtek ALC287` · `ELAN06A1` · `WACF2200` · `4K OLED eDP AUX DPCD 11-bit Brightness`
