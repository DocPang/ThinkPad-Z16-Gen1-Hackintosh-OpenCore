# ThinkPad Z16 Gen 1 Hackintosh — AI Agent Operating & Debugging Guide

This document is written specifically for **AI coding/system agents** (Claude, Gemini, Codex, Cursor, etc.) assisting a human user in installing, adapting, maintaining, or debugging this **Lenovo ThinkPad Z16 Gen 1** macOS Tahoe 26.7.3 (Build `25G342`) OpenCore 1.0.8 Hackintosh solution.

Read this entire file **before** editing `config.plist`, compiling any kext, modifying ACPI tables, or running commands on the target machine.

---

## 1. Non-Negotiable Safety Guardrails

Violating any of these rules can brick the user's boot flow, corrupt their ESP, or cause unrecoverable kernel panics:

1. **NEVER modify or overwrite `EFI/OC/config.stable.plist`**:
   - `config.stable.plist` is the user's last-known-good recovery anchor. All experimental changes go into `config.plist` only after explicit user confirmation.
2. **NEVER modify `/System` (Keep SSV 100% Sealed)**:
   - Do not disable Sealed System Volume, do not suggest OCLP root patches, and do not copy kexts into `/System/Library/Extensions/`.
   - Post-install system kexts (`RBAMDFramebuffer.kext`, `AmdAcpDmic.kext`) belong exclusively in **`/Library/Extensions/`** and are linked via `sudo kmutil install --update-all --check-rebuild`.
3. **ALWAYS double-validate `config.plist` before deploying**:
   - Run `plutil -lint <config.plist>` (must return `OK`) **AND** `ocvalidate <config.plist>` (must return **0 issues**).
4. **ALWAYS use immutable versioned filenames for custom kexts**:
   - Never overwrite a live kext in-place with the same filename (e.g., use `RembrandtGPU-opt8.kext` -> `RembrandtGPU-opt9.kext`), otherwise `config.stable.plist` will silently inherit your untested binary.
   - Strip all macOS AppleDouble `._*` metadata files (`COPYFILE_DISABLE=1`, `find ... -name '._*' -delete`) before copying onto FAT32 ESP.
5. **ALWAYS cleanly unmount the EFI System Partition (ESP) before rebooting**:
   - Run `diskutil unmount /dev/disk0s1` and verify `Mounted: No` before any reboot/shutdown to prevent FAT32 corruption.
6. **NEVER write raw bytes to arbitrary ThinkPad EC RAM**:
   - Use documented ACPI/WMI interfaces (`ReYogaSMC` / `SSDT-ThinkPad` / `z16-fand`). Arbitrary EC RAM writes can trigger instant thermal shutdowns or EC lockups.
7. **NEVER publish unsanitized SMBIOS identifiers**:
   - Before any `git push` or public release, verify `PlatformInfo -> Generic` (`MLB`, `SystemSerialNumber`, `SystemUUID`, `ROM`) are blanked/placeholdered.

---

## 2. Target Hardware Profile & Known Silicon Quirks

- **Reference Machine**: Lenovo ThinkPad Z16 Gen 1 (`21D4FVT001` FVT; compatible with retail Z16 Gen 1)
- **CPU**: AMD Zen 3+ Rembrandt 8C/16T (`Family 25 Model 68`, FVT `100-000000544-40_Y`, retail equiv Ryzen 7 PRO 6850H / Ryzen 9 PRO 6950H; 6C/12T retail is Ryzen 5 PRO 6650H)
- **iGPU**: AMD Radeon 680M (`1002:1681`, RDNA2 12 CU, drives internal 4K OLED eDP `LEN4146` `3840x2400`)
- **dGPU**: AMD Radeon RX 6500M (`1002:743f`, Navi 24 / Beige Goby, 4 GB GDDR6, **MUXless / headless** — no physical display outputs wired)
- **Wi-Fi**: Qualcomm FastConnect 6900 / WCN6855 (`17cb:1103`, soldered)
- **Bluetooth**: Qualcomm WCN6855 2.1 USB (`10ab:9309`, ROM `0x00130201`)
- **Audio**: Realtek ALC287 (`10ec:0287`, `alcid=11`) + 4× Cirrus Logic CS35L41 (`ACPI\CSC3551`, subsys `17AA:22F2`) + AMD ACP 6.0 PDM DMIC (`1022:15e2 rev 0x60`)
- **Input**: ELAN I2C ForcePad (`ELAN06A1`, `TPD0`, native GPIO IRQ) + Wacom I2C Touchscreen (`WACF2200`, `TPNL`, polling) + PS/2 Keyboard & TrackPoint (`LEN0071` / `LEN030D`)
- **USB / USB4**: 5× AMD xHCI (`XHC0..XHC4`) + 2× USB4 Host Routers (`NHI0 1022:162e`, `NHI1 1022:162f` — no macOS CM driver)

---

## 3. Hard-Won Technical "Do NOTs" (Dead Ends Already Proven)

Do **not** waste the user's reboot cycles re-discovering these proven dead ends:

1. **RX 6500M (`Navi24GPU`) — Do NOT spoof `device-id` to `0x73ff`**:
   - Spoofing `0x73ff` causes Apple's `AMDRadeonX6000Framebuffer` (`AMDRadeonNavi23Controller`) to attach to the headless MUXless dGPU and hang display bringup. Keep real PCI ID `0x743f` and let `Navi24GPU` patch `__ZL15deviceTypeTable` and `_DeviceCapabilityTbl` in `AMDRadeonX6810HWLibs`.
2. **RX 6500M (`Navi24GPU`) — Do NOT call `AMDSWScheduler::reset()` after powerUp**:
   - Calling `reset()` zeroes `ctx[12].submitted` (`0x6c`) after channel 18 VMPT has submitted stamp 1, causing `timestampUpdated()` to reject `*fenceCpu == 1` forever (VMPT fence deadlock).
3. **680M (`RembrandtGPU`) — Do NOT enable `-rbgpuwarmforce` blindly**:
   - Unconditional boot-time `Mode2Reset` under `-rbgpunosmubringup` allows `RBAMDFramebuffer` + AGDC to pass but prevents `AMDNavi21GraphicsAccelerator` from publishing (hangs on Apple progress bar). Use `-rbgpuwarmreset` (conditional warm-state detection) instead.
4. **680M (`RembrandtGPU`) — Do NOT hard-cap `RBGPUGfxClkMax` to 1400 MHz**:
   - Live testing proved capping 680M at 1400 MHz causes UI lag (`Device Utilization %=100`) without reducing package power. Keep dynamic 400–2200 MHz + `GFXOFF` (`smu_auto_gfxoff_rc=0`).
5. **AMD ACP 6.0 Mic (`AmdAcpDmic`) — Do NOT clear `ACP_CLKMUX_SEL` in `stop()`**:
   - `ACP_CLKMUX_SEL` is in a shared clock domain with the HDA speaker codec; clearing it breaks speaker audio.
6. **macOS Tahoe 26 Audio — Do NOT look for `/System/Library/Extensions/AppleHDA.kext`**:
   - Apple removed `AppleHDA.kext` in macOS 26 Tahoe. Audio relies on **`SimpleHDA.kext`** (`Lilu -> AppleALC -> SimpleHDA` + `Kernel -> Quirks -> DisableLinkeditJettison = true`) + `CirrusAudioFixup-warm4.kext`.
7. **Warm Reboot Quirk (`shutdown -r now` vs `/sbin/reboot -q`)**:
   - Orderly `shutdown -r now` runs `CGXShutdownDisplays` teardown that can leave 680M DCN in a state where the next boot stalls at console (`qwx0: SCAN -> SCAN`).
   - For automated/remote macOS-to-macOS reboots, prefer `sync && sync && sudo /sbin/reboot -q`. If a user's machine stalls on warm reboot, instruct them to perform a **full power-off cold boot**.
8. **Touchscreen (`WACF2200`) vs Touchpad (`ELAN06A1`)**:
   - Do **not** disable `VoodooI2C` or `VoodooI2CHID` on non-touchscreen Z16 models—the ELAN touchpad depends on `VoodooI2C`.
   - `TPD0` uses native GPIO IRQ (`gpioPin=8`). Only `TPNL` (`WACF2200`) uses polling (`ForcePolling=true`).
9. **macOS Shell Gotcha**:
   - On macOS `zsh`, `log` is a shell builtin. Always invoke `/usr/bin/log show ...` with the full path.

---

## 4. Architecture & Boot Arguments Reference

### Active `boot-args` Breakdown
```text
-v keepsyms=1 -lilubetaall -FIBeta -FIPeriodic revpatch=sbvmm,cpuname -rbgpunosmubringup -z16tmr80 -rbgpufbhidpi -rbgpufbnative rbgpufbatymb=5 alcid=11 -qwzon -amdcppcactive -btlfxboardid -rbgpuwarmreset rbgpuworkingsetmb=4096 -rbgpuhevc -rbgpufbnocrumb rbgpuvblhz=59910 rbgpuretiresub=4
```

| Flag | Module | Purpose |
| --- | --- | --- |
| `-v keepsyms=1` | XNU / Lilu | Verbose boot + kernel symbols for panic backtraces |
| `-lilubetaall -FIBeta -FIPeriodic` | `Lilu` / `ForgedInvariant` | Enable on Tahoe 26 + periodic TSC sync |
| `revpatch=sbvmm,cpuname` | `RestrictEvents` | OTA updates (`sbvmm`) + clean CPU branding |
| `-rbgpunosmubringup -z16tmr80` | `RembrandtGPU` | Skip conflicting SMU bringup; Z16 TMR 80 MB sizing |
| `-rbgpufbhidpi -rbgpufbnative rbgpufbatymb=5` | `RBAMDFramebuffer` | 4K OLED HiDPI + native panel timing + ATY port config |
| `-rbgpuwarmreset` | `RembrandtGPU` | Conditional early SMU13 Mode2 reset on dirty warm boot |
| `rbgpuworkingsetmb=4096` | `RembrandtGPU` | 4 GB GART working set (lower to `2048` on 16 GB RAM models) |
| `-rbgpuhevc -rbgpufbnocrumb rbgpuvblhz=59910 rbgpuretiresub=4` | `RembrandtGPU` / `RBAMDFramebuffer` | HEVC hooks, VBL 59.910 Hz cadence, submission retire tuning |
| `alcid=11` | `AppleALC` / `SimpleHDA` | Realtek ALC287 layout ID for Z16 |
| `-qwzon` | `QwzWifi` / `QwzAirport` | Required master enable + driver-level boot auto-on Wi-Fi |
| `-amdcppcactive` | `AMDRyzenCPUPowerManagement` | Active AMD CPPC frequency scaling |
| `-btlfxboardid` | `BlueToolFixup-v3` | Patch `bluetoothd` board-id check on Sonoma+ |

### Module Ownership Map
- **Modified Upstream Forks**: `Radeonized-src/` (`RembrandtGPU` + `RBAMDFramebuffer`), `qwx-macos/` (`QwzWifi` + `QwzAirport`), `qca-bt-macos/BlueToolFixup/` (`BlueToolFixup-v3`), `audio-src/CirrusAudioFixup/` (`CirrusAudioFixup-warm4`), `build/efi-touchpad-fast-v5/` (`VoodooI2CHID-elan-fast-v5`).
- **Original From-Scratch Modules**: `navi24-macos/` (`Navi24GPU`), `acp-dmic-macos/` (`AmdAcpDmic`), `qca-bt-macos/QcaBluetoothFirmware/` (`QcaBluetoothFirmware`), `build/z16-boot-power/` (`Z16BootCap.efi` + `Z16BootUnlock.kext`), `acpi/SSDT-*.dsl`, `z16_admin/`.

---

## 5. Adapting `config.plist` for Different User Hardware

When a user asks you to adapt this EFI to their specific Z16 variant, apply **only** these targeted edits and re-run `ocvalidate`:

1. **6-Core CPU (`Ryzen 5 PRO 6650H`)**:
   - In `Kernel -> Patch`, locate the 3 `Force cpuid_cores_per_package` patches and change the core-count byte in `Replace` from `08` to `06`.
   - If ACPI CPU topology stalls, trim `SSDT-PLUG-ALT.aml` from 16 threads (`0x00..0x0F`) to 12 (`0x00..0x0B`).
2. **16 GB RAM**:
   - Change `rbgpuworkingsetmb=4096` -> `rbgpuworkingsetmb=2048` (or `1536`) in `boot-args`.
3. **iGPU-Only (No RX 6500M)**:
   - Set `Navi24GPU-v0150.kext` -> `Enabled = false` under `Kernel -> Add`.
4. **FHD+ 1920×1200 IPS Panel (Non-OLED)**:
   - Optional: remove `-rbgpufbhidpi` from `boot-args` for native 1x scaling.
   - Warn the user that eDP AUX DPCD 11-bit backlight (`0x720..0x727`) is OLED-specific; inspect `ioreg -r -c RBAMDFramebuffer -l` to check whether the IPS panel exposes AUX DPCD or PWM backlight.
5. **Retail BIOS Incompatible with `Z16BootCap.efi`**:
   - If boot hangs before OpenCore kernel handoff on a different BIOS version, set `Z16BootCap.efi` -> `Enabled = false` under `UEFI -> Drivers` (and optionally disable `Z16BootUnlock.kext`).
6. **Intel Laptops**:
   - Immediately stop and inform the user this EFI cannot be used on Intel hardware.

---

## 6. Standard Diagnostic & Triage Commands (Run Over SSH)

When troubleshooting a live Z16 macOS system, collect evidence **before** proposing fixes:

```bash
# 1. Verify loaded custom kexts & /Library/Extensions status
kmutil showloaded --list-only | grep -iE "Rembrandt|RBAMD|Navi24|AmdAcp|Qwz|Qca|BlueTool|Cirrus|SimpleHDA|VoodooI2C|Z16Boot"

# 2. Check 680M GPU, SMU clocks, GFXOFF, and OLED backlight telemetry
ioreg -r -c RembrandtGPUPeer -l | grep -iE "RBGPU|smu|gfxoff|vcn|warm"
ioreg -r -c RBAMDFramebuffer -l | grep -iE "RBFB|Backlight|Dpcd|Hpd|Vbl"

# 3. Check RX 6500M headless compute telemetry
ioreg -r -c Navi24Peer -l | grep -iE "N24_"

# 4. Check AMD ACP 6.0 internal mic telemetry
ioreg -r -c AmdAcpDmicDevice -l | grep -iE "AcpDmic_"

# 5. Check Z16BootUnlock SMU power cap/unlock status
ioreg -r -c Z16BootUnlock -l

# 6. Check Wi-Fi, Bluetooth, and Audio stack
ioreg -r -c QwzAirport -l | head -n 40
system_profiler SPAudioDataType SPDisplaysDataType SPBluetoothDataType

# 7. Inspect recent boot kernel logs (always use /usr/bin/log on zsh)
/usr/bin/log show --last boot --predicate 'eventMessage CONTAINS "Radeonized" OR eventMessage CONTAINS "Navi24GPU" OR eventMessage CONTAINS "AmdAcpDmic" OR eventMessage CONTAINS "Qwz" OR eventMessage CONTAINS "Cirrus"' --style compact | tail -n 120
```

### Quick Triage Decision Tree
- **Stalls at verbose console (`qwx0: SCAN -> SCAN`) after warm reboot**: Have the user cold-boot (full power off). Verify `RBAMDFramebuffer.kext` in `/Library/Extensions/` matches the active `RembrandtGPU` build.
- **No sound on speakers after warm reboot**: Check `CirrusAudioFixup` status in `ioreg`; verify `SimpleHDA.kext` is loaded after `AppleALC.kext` and `DisableLinkeditJettison = true`.
- **Internal mic missing**: Verify `/Library/Extensions/AmdAcpDmic.kext` is approved in **System Settings -> Privacy & Security** and rebuilt via `kmutil install --update-all --check-rebuild`.
- **High idle power / loud fan**: Check `sudo powermetrics -n 1 -i 2000 --samplers cpu_power,interrupts` for `I2CB` (touchscreen) IRQ rate or runaway userspace processes; verify `z16-fand` is running.
- **Panic or boot loop after a change**: Never guess—have the user restore `config.stable.plist` via USB ESP or Windows `mountvol S: /S`, then inspect `/Library/Logs/DiagnosticReports/*.panic` over SSH.
