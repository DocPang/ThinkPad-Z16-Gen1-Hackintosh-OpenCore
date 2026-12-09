# ThinkPad Z16 Gen 1 — macOS Tahoe 26.7.3 黑苹果完整方案

**简体中文** | [English](README.en.md)

**双显卡（Radeon 680M 4K OLED + RX 6500M Metal 3）· 原生 WCN6855 Wi-Fi/蓝牙 · 自研 AMD ACP 6.0 麦克风 · 100% 保持 `/System` 签名封存**

- **系统版本**：macOS Tahoe 26.7.3 (Build `25G342`) · **引导程序**：OpenCore 1.0.8 · **平台**：AMD Ryzen 6000 (Rembrandt)
- **核心文档**：[人类从零入门指南 (`INSTALL_GUIDE.md`)](INSTALL_GUIDE.md) · [AI 助手操作手册 (`AI_GUIDE.md`)](AI_GUIDE.md) · [许可证与上游致谢 (`NOTICE.md`)](NOTICE.md)

> **安全提示**：本仓库中的 `EFI/OC/config.plist` 已脱敏，填入的是 `MacBookPro16,2` 占位三码。启动或登录 Apple ID / iCloud 之前，请务必使用 [GenSMBIOS](https://github.com/corpnewt/GenSMBIOS) 重新生成专属的 `MLB`、`SystemSerialNumber`、`SystemUUID` 与 `ROM`（位于 `PlatformInfo -> Generic`），并用 `ocvalidate` 校验通过。

> **强烈推荐 AI 辅助排障**：开启远程登录（SSH）后，直接把 [`AI_GUIDE.md`](AI_GUIDE.md) 交给 Claude、Gemini、Codex 或 Cursor，即可让 AI 严格遵守硬件红线并避开已验证的死胡同。

---

## 硬件适配状态总览

本方案在 **Lenovo ThinkPad Z16 Gen 1 (`21D4FVT001`)** 上开发并实测通过，运行 **macOS Tahoe 26.7.3 (Build `25G342`)** + **OpenCore 1.0.8**，同时兼容市售正式版 Z16 Gen 1 各配置（详见 [不同硬件配置适配说明](#不同硬件配置适配说明)）。

| 模块 | 硬件 / PCI / ACPI ID | 状态 | 驱动与实现方案 |
| --- | --- | :---: | --- |
| **处理器 (CPU)** | AMD Eng Sample `100-000000544-40_Y`（Zen 3+ Rembrandt 8核16线程，对应市售 Ryzen 7 PRO 6850H） | ✅ | `AMDRyzenCPUPowerManagement` (`-amdcppcactive`) + `ForgedInvariant` + `SSDT-PLUG-ALT.aml` |
| **核显 (主显示)** | AMD Radeon 680M (`1002:1681`, RDNA2 12 CU) | ✅ | `RembrandtGPU-opt8.kext` + `RBAMDFramebuffer.kext` (v0.1.2)：Metal 3、4K HiDPI（`3840×2400` / 逻辑 `1920×1200` @ 60 Hz）、4096 MB GART、SMU13 400–2200 MHz 动态调频 + GFXOFF |
| **独显 (计算/渲染)** | AMD Radeon RX 6500M (`1002:743f`, Navi 24, 4 GB GDDR6) | ✅ | **`Navi24GPU-v0150.kext`** *(从零自研)*：无头 Metal 3 计算与渲染加速卡（支持 FCP、DaVinci Resolve、Blender、Metal ML） |
| **4K OLED 亮度调节** | 16" 4K OLED (`LEN4146`, 11-bit eDP AUX) | ✅ | `RBAMDFramebuffer.kext` (v0.1.2)：原生 VESA eDP 1.4b AUX DPCD (`0x720..0x727`) 自动探测精确 11-bit (`0..2047`) 线性亮度 |
| **Wi-Fi 6** | Qualcomm FastConnect 6900 / WCN6855 (`17cb:1103`) | ✅ | `QwzWifi-qwx19b.kext` + `QwzAirport-fix4.kext` (v0.3.18)：原生 802.11ax Wi-Fi，驱动级开机自动开启 (`-qwzon`) |
| **蓝牙** | Qualcomm WCN6855 2.1 (`10ab:9309`, ROM `0x00130201`) | ✅ | **`QcaBluetoothFirmware.kext`** *(从零自研)* + `BlueToolFixup-v3.kext`（修复 BLE 随机地址 `STATUS 718`） |
| **四扬声器与 3.5mm** | Realtek ALC287 + 4× Cirrus Logic CS35L41 (`CSC3551`) | ✅ | `AppleALC` (`alcid=11`) + `SimpleHDA.kext` + `CirrusAudioFixup-warm4.kext`（I2C 功放复位重试） |
| **内置麦克风** | AMD ACP 6.0 PDM DMIC (`1022:15e2 rev 0x60`) | ✅ | **`AmdAcpDmic.kext` (v0.1.1)** *(从零自研，安装于 `/Library/Extensions`)*：原生 `IOAudioDevice` 实时采集 PDM 音频 |
| **触控板与小红点** | ELAN ForcePad (`ELAN06A1`) + PS/2 TrackPoint (`LEN030D`) | ✅ | `VoodooI2C`（`TPD0` 原生 GPIO 中断）+ `VoodooI2CHID-elan-fast-v5.kext` + `VoodooPS2Controller` |
| **触控屏** | Wacom I2C (`WACF2200`, `TPNL`) | ⚠️ | 通过 `VoodooI2CHID-elan-fast-v5.kext` 可用（轮询模式；`I2CB` 空闲中断持续调优中） |
| **摄像头** | SunplusIT RGB (`04F2:B768`) | ✅ | 原生 UVC 免驱（`USBToolBox` + `UTBDefault` + `SSDT-USB-RHUB.aml`，*红外人脸识别不支持*） |
| **电池与 EC 传感器** | ThinkPad 16-bit EC (`EC0`) | ✅ | `VirtualSMC` + `ECEnabler` + `SMCBatteryManager` + `SMCProcessorAMD` + `ReYogaSMC` (v2.2.1) + `SSDT-ThinkPad.aml` |
| **开机功耗与温控** | AMD Rembrandt MP1 SMU + ThinkPad EC 风扇 | ✅ | **`Z16BootCap.efi`** + **`Z16BootUnlock.kext`**（开机锁定 35W / 80°C -> 进系统 45 秒后自动解锁）+ `SSDT-FAN-LVL5.aml` |
| **USB-C / USB 3.2 与 PD** | 5× AMD xHCI (`XHC0..XHC4`) | ✅ | 全接口 USB 3.2 数据传输与 USB-PD 充电正常 |
| **外接显示器 / USB4** | USB-C DP Alt Mode / HDMI 拓展坞 / `NHI0..1` | ❌ | 硬件可检测 `HPD4`，但 `RBAMDFramebuffer` 目前仅驱动内置 eDP Pipe 0（如需 4K60 外接屏可使用 DisplayLink 拓展坞） |
| **指纹 / AirDrop** | Goodix (`27C6:658C`) / AWDL | ❌ | macOS 暂不支持 |

---

## 核心工程亮点

1. **双显卡协同点亮（`Radeon 680M` + `RX 6500M`）**
   - **680M 核显**：基于 [FranciumOS-org/Radeonized](https://github.com/FranciumOS-org/Radeonized) 深度定制，实现原生 VESA eDP 1.4b AUX DPCD 11-bit (`0..2047`) 线性 OLED 亮度调节、`-rbgpuwarmreset` 热重启早期 SMU13 Mode2 复位、`opt8` 无锁 `free()` 热路径、4096 MB GART 工作集以及 SMU13 动态调频 + `GFXOFF` 门控。
   - **RX 6500M 独显（`Navi24GPU-v0150.kext`）**：从零编写，通过 Lilu Hook `AMDRadeonX6810HWLibs` 与 `AMDRadeonX6000`（单 SDMA 队列重映射、Navi 24 PSP/SMU/PPTable 适配、SMU Mode 1 Reset 热重启恢复、VMPT Fence 死锁修复），将无头 MUXless Navi 24（Beige Goby）成功带起为 Metal 3 计算/渲染加速卡。
2. **从零自研 AMD ACP 6.0 内置麦克风驱动（`AmdAcpDmic.kext v0.1.1`）**
   - 面向 AMD Yellow Carp / Rembrandt ACP 6.0 (`1022:15e2 rev 0x60`) PDM DMIC 的原生 `IOAudioDevice` / `IOAudioEngine` 驱动，安装于 `/Library/Extensions`，完全无需触碰 `/System`。
3. **原生高通 WCN6855 Wi-Fi 与蓝牙**
   - 将 [f0xeri/qwz-macos](https://github.com/f0xeri/qwz-macos) 从 WCN7850 移植至 **WCN6855 (`17cb:1103`)**，加入 `qwx19b` 入网与 MAC 状态机修复以及 `fix4` 驱动级开机自动开启 Wi-Fi (`-qwzon`)，无需任何守护进程脚本。
   - 配套自研 `QcaBluetoothFirmware.kext`（USB DFU 固件加载器）与魔改 `BlueToolFixup-v3.kext`（在 BLE 扫描前自动注入 Static Random Address `0x2005`，彻底解决 `STATUS 718`）。
4. **macOS Tahoe 26+ 四扬声器音频方案**
   - 结合 `AppleALC` (`alcid=11`)、[laobamac/SimpleHDA](https://github.com/laobamac/SimpleHDA)（不破坏 `/System` 签名恢复原生 AppleHDA 音频栈）以及定制 `CirrusAudioFixup-warm4.kext`（I2C 功放复位重试 + `CirrusReinit`）。
5. **纯 EFI 阶段开机温控保护（`Z16BootCap.efi` + `Z16BootUnlock.kext`）**
   - 解决 AMD 笔电跑码启动阶段满载 55W / 96–100°C 过热问题：在 OpenCore 移交内核前直接通过 Rembrandt MP1 SMU 锁定 **35W / 80°C**，进入 macOS 45 秒后自动解锁恢复 **45W / 54W / 95°C** 满血释放。

---

## 仓库目录结构

```text
.
├── README.md                     # 中文项目总览、硬件状态表与上游致谢（默认主页）
├── README.en.md                  # 英文项目总览 (English README)
├── INSTALL_GUIDE.md              # 人类从零安装与排障指南（零基础到桌面）
├── AI_GUIDE.md                   # AI 助手操作手册、硬件红线与排障决策树
├── NOTICE.md                     # 第三方开源许可证与法律声明汇总
├── QUALCOMM_FIRMWARE_NOTICE.txt  # 高通 linux-firmware 再分发法定声明
├── EFI/                          # 已通过 ocvalidate 校验的 OpenCore 1.0.8 EFI（三码已脱敏）
├── LE_Kexts/                     # 进系统后需安装至 /Library/Extensions 的两个驱动
└── src/                          # 本项目原创及定制驱动源码与 ACPI SSDT
    ├── AmdAcpDmic/
    ├── Navi24GPU/
    ├── QcaBluetoothFirmware/
    ├── BlueToolFixup-v3/
    ├── Z16BootPower/
    └── acpi/
```

### 快速安装步骤
*（完整的 BIOS 设置、双系统分区、在线恢复制作与 SSH/AI 排障流程，请阅读 [`INSTALL_GUIDE.md`](INSTALL_GUIDE.md)。）*

1. 将 `EFI/` 复制到 FAT32 格式的安装 U 盘 ESP 分区，并在 `EFI/OC/config.plist` 中生成专属的 **`MacBookPro16,2`** 三码（`MLB`、`SystemSerialNumber`、`SystemUUID`、`ROM`）。
2. 根据你的具体机型对照下方 [不同硬件配置适配说明](#不同硬件配置适配说明) 微调配置，并用 `ocvalidate` 验证（要求 **0 issues**）。
3. 使用 OpenCore 在线恢复（`macrecovery.py`）安装 macOS Tahoe 26.7.3。
4. 首次进入桌面后，将 `LE_Kexts/` 下的两个驱动安装到 `/Library/Extensions/`（全程保持 `/System` 100% 封存）：
   ```bash
   sudo cp -R LE_Kexts/RBAMDFramebuffer.kext LE_Kexts/AmdAcpDmic.kext /Library/Extensions/
   sudo chown -R root:wheel /Library/Extensions/RBAMDFramebuffer.kext /Library/Extensions/AmdAcpDmic.kext
   sudo chmod -R 755 /Library/Extensions/RBAMDFramebuffer.kext /Library/Extensions/AmdAcpDmic.kext
   sudo kmutil install --update-all --check-rebuild
   ```
   在 **系统设置 -> 隐私与安全性** 中允许加载系统扩展并重启。

---

## 不同硬件配置适配说明

| 机型 / 配置变体 | 兼容性 | 必做调整 |
| --- | :---: | --- |
| **正式版 Z16 Gen 1（Ryzen 7 PRO 6850H / Ryzen 9 PRO 6950H，8核16线程）** | ✅ 直接适用 | 仅需生成专属三码。若个别正式版 BIOS 与 `Z16BootCap.efi` 冲突，可在 `UEFI -> Drivers` 中禁用它。 |
| **正式版 Z16 Gen 1（Ryzen 5 PRO 6650H，6核12线程）** | ✅ 改配置可用 | 将 `Kernel -> Patch` 中的 3 条 `Force cpuid_cores_per_package` 补丁从 **8 核 (`08`)** 改为 **6 核 (`06`)**；可选将 `SSDT-PLUG-ALT.aml` 裁剪为 12 线程（`0x00..0x0B`）。 |
| **16 GB 内存版本** | ✅ 建议微调 | 在 `boot-args` 中将 `rbgpuworkingsetmb=4096` 调低为 **`rbgpuworkingsetmb=2048`**（或 `1536`）。 |
| **无独显版本（仅 680M 核显，无 RX 6500M）** | ✅ 更简洁 | 在 `Kernel -> Add` 中将 `Navi24GPU-v0150.kext` 设为 `Enabled = false`。 |
| **无触控屏版本** | ✅ 功耗更低 | 保持 `VoodooI2C` 与 `VoodooI2CHID` 开启（ELAN ForcePad 触控板 `TPD0` 依赖它们）。 |
| **1920×1200 (FHD+) IPS 非 OLED 屏** | ⚠️ 轻微差异 | 可选移除 `-rbgpufbhidpi`。背光协议可能与 4K OLED eDP AUX DPCD 存在差异，需实测。 |
| **Intel 平台笔记本（i5 / i7）** | ❌ 不适用 | 本方案仅适用于 AMD Ryzen 6000 (Rembrandt) 平台。 |
| **其他 AMD Ryzen 6000 笔记本** | ⚠️ 仅供参考 | 切勿整套照搬 EFI；请移除 ThinkPad 专属 SSDT 与驱动（`SSDT-FAN-LVL5`、`SSDT-ThinkPad`、`ReYogaSMC`、`CirrusAudioFixup`、`ECEnabler`、`alcid=11`）。 |

---

## 逐模块上游来源与定制改进说明

### A. 深度魔改 / 移植的上游模块

| 模块 | 上游来源与基线 | 针对 Z16 的核心修改与适配 |
| --- | --- | --- |
| **`RembrandtGPU-opt8.kext` + `RBAMDFramebuffer.kext` (v0.1.2)** | [FranciumOS-org/Radeonized](https://github.com/FranciumOS-org/Radeonized) (commit `6e659b4`) | 原生 VESA eDP 1.4b AUX DPCD (`0x720..0x727`/`0x734`) 11-bit (`0..2047`) 线性 OLED 亮度控制；`-rbgpuwarmreset` 热重启早期 SMU13 Mode2 复位；`opt8` 无锁 `free()` 热路径与 4096 MB GART 工作集；运行时 SMU13 频率/GFXOFF 控制；HUBP 防护；VCN 3.1.1 诊断钩子。 |
| **`QwzWifi-qwx19b.kext` + `QwzAirport-fix4.kext` (v0.3.18)** | [f0xeri/qwz-macos](https://github.com/f0xeri/qwz-macos)（GPL-2.0-only；上游涵盖 [OpenBSD](https://github.com/openbsd/src) `qwz(4)`/`net80211`、[laobamac/itlwm](https://github.com/laobamac/itlwm)、[OpenIntelWireless/itlwm](https://github.com/OpenIntelWireless/itlwm)、[HeliPort](https://github.com/OpenIntelWireless/HeliPort)、[linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git)） | 从 WCN7850 (`17cb:1107`) 移植至 **WCN6855 / FastConnect 6900 (`17cb:1103`)** 并集成 WCN6855 固件；`qwx19b` 序列化入网与 MAC 状态机切换；`fix4` 实现驱动级开机自动开启 Wi-Fi (`-qwzon`)，零 `LaunchDaemon` 依赖。 |
| **`BlueToolFixup-v3.kext`** | [acidanthera/BrcmPatchRAM](https://github.com/acidanthera/BrcmPatchRAM)（`BlueToolFixup`，作者 Dhinak G，BSD-3-Clause） | Hook `IOUSBHostDevice::deviceRequest`，在 `HCI_LE_Set_Scan_Parameters` (`0x200B`/`0x2041`) 之前自动注入合法 Static Random Address (`0x2005`)，修复高通 WCN6855 在 macOS Tahoe 下的 `LE_Scan STATUS 718`。 |
| **`CirrusAudioFixup-warm4.kext`** | [hoaug-tran/CirrusAudioFixup](https://github.com/hoaug-tran/CirrusAudioFixup) | 启用 ThinkPad Z16 Gen 1 (`0x17AA22F2`) CS35L41 生产支持、I2C 功放硬件复位重试（`prepareBringUpRetry`）以及用于热重启恢复的运行时 `CirrusReinit` 触发机制。 |
| **`VoodooI2CHID-elan-fast-v5.kext` (v1.0.5)** | [hoaug-tran/VoodooI2C](https://github.com/hoaug-tran/VoodooI2C)（commit `1a1ae9a`，[VoodooI2C/VoodooI2C](https://github.com/VoodooI2C/VoodooI2C) 的 AMD 分支） | 新增 `WACF2200` 触控屏配置与自适应空闲轮询（`40ms`），同时保留 `TPD0` (`ELAN06A1`) 原生 GPIO 中断。 |

### B. 本项目从零原创模块

| 模块 | 功能定位 | 技术参考 |
| --- | --- | --- |
| **`Navi24GPU-v0150.kext`** | AMD Radeon RX 6500M (`1002:743f`, Navi 24 / Beige Goby) 无头 Metal 3 计算与渲染驱动 | [acidanthera/Lilu](https://github.com/acidanthera/Lilu) SDK、Linux `amdgpu` Navi 24 规范、`linux-firmware` (`beige_goby_*.bin`) |
| **`AmdAcpDmic.kext` (v0.1.1)** | AMD ACP 6.0 PDM 内置麦克风 (`1022:15e2 rev 0x60`) 原生 `IOAudioDevice` / `IOAudioEngine` 驱动 | Linux 内核 `sound/soc/amd/yc/` 寄存器定义 |
| **`QcaBluetoothFirmware.kext`** | 高通 WCN6855 2.1 (`10ab:9309`, ROM `0x00130201`) USB DFU rampatch + NVM 固件上传驱动 | Linux `drivers/bluetooth/btusb.c` QCA DFU 协议、`linux-firmware` (`qca/`) |
| **`Z16BootCap.efi` + `Z16BootUnlock.kext`** | 开机阶段 35W / 80°C AMD Rembrandt MP1 SMU 功耗限制 + 进系统 45 秒后自动解锁与运行时 SMU 控制 | [FlyGoat/RyzenAdj](https://github.com/FlyGoat/RyzenAdj)（Rembrandt MP1 SMU mailbox） |
| **定制 ACPI SSDT** | `SSDT-PLUG-ALT`、`SSDT-EC`、`SSDT-USBX`、`SSDT-USB-RHUB`、`SSDT-FAN-LVL5`、`SSDT-ThinkPad` | ThinkPad Z16 Gen 1 原生 ACPI DSDT/SSDT 提取 |

### C. 原样使用的上游组件

- **[Acidanthera](https://github.com/acidanthera)**：[OpenCorePkg](https://github.com/acidanthera/OpenCorePkg) (1.0.8)、[Lilu](https://github.com/acidanthera/Lilu)、[VirtualSMC](https://github.com/acidanthera/VirtualSMC)（`VirtualSMC`、`SMCBatteryManager`）、[AppleALC](https://github.com/acidanthera/AppleALC)、[NVMeFix](https://github.com/acidanthera/NVMeFix)、[RestrictEvents](https://github.com/acidanthera/RestrictEvents)、[VoodooPS2](https://github.com/acidanthera/VoodooPS2)、[VoodooInput](https://github.com/acidanthera/VoodooInput)
- **[AMD-OSX/AMD_Vanilla](https://github.com/AMD-OSX/AMD_Vanilla)** · **[trulyspinach/SMCAMDProcessor](https://github.com/trulyspinach/SMCAMDProcessor)**（`AMDRyzenCPUPowerManagement`、`SMCProcessorAMD`）· **[ChefKissInc/ForgedInvariant](https://github.com/ChefKissInc/ForgedInvariant)**（[git.chefkiss.dev/AppleHax/ForgedInvariant](https://git.chefkiss.dev/AppleHax/ForgedInvariant)）
- **[hoaug-tran/ReYogaSMC](https://github.com/hoaug-tran/ReYogaSMC)**（基于 [zhen-zen/YogaSMC](https://github.com/zhen-zen/YogaSMC)）· **[hoaug-tran/VoodooI2C](https://github.com/hoaug-tran/VoodooI2C)** 与 **[VoodooI2C/VoodooGPIO](https://github.com/VoodooI2C/VoodooGPIO)**
- **[1Revenger1/ECEnabler](https://github.com/1Revenger1/ECEnabler)** · **[laobamac/SimpleHDA](https://github.com/laobamac/SimpleHDA)** · **[USBToolBox](https://github.com/USBToolBox/tool)** · **AppleMCEReporterDisabler**（XLNC / Dortania）

---

## 必须保留的第三方开源声明

完整许可证文本见 [`NOTICE.md`](NOTICE.md) 与 [`QUALCOMM_FIRMWARE_NOTICE.txt`](QUALCOMM_FIRMWARE_NOTICE.txt)：

- **QwzWifi / OpenBSD BSD-4-Clause 致谢声明**：
  - *This product includes software developed by Jonathan Stone and Jason R. Thorpe for the NetBSD Project.*
  - *This product includes software developed by Charles Hannum.*
- **固件再分发声明**：内置的高通（`WCN6855` Wi-Fi/BT）与 AMD（`beige_goby_*`）固件均来源于 [linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git)，受各自上游再分发许可条款约束。

## 支持硬件 ID 与检索关键词

`ThinkPad Z16 Gen 1 Hackintosh` · `ThinkPad Z16 黑苹果` · `macOS Tahoe 26` · `OpenCore 1.0.8` · `AMD Ryzen 6000 Rembrandt` · `Ryzen 7 PRO 6850H` · `Ryzen 9 PRO 6950H` · `Ryzen 5 PRO 6650H` · `Radeon 680M (1002:1681)` · `RX 6500M / Navi 24 / Beige Goby (1002:743f)` · `Qualcomm FastConnect 6900 / WCN6855 (17cb:1103, 10ab:9309)` · `AMD ACP 6.0 PDM DMIC (1022:15e2)` · `Cirrus Logic CS35L41 (CSC3551, 17AA:22F2)` · `Realtek ALC287` · `ELAN06A1` · `WACF2200` · `4K OLED eDP AUX DPCD 11-bit Brightness`
