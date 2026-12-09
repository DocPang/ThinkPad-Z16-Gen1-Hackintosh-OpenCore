# ThinkPad Z16 Gen 1 黑苹果从零开始完全入门指南（面向人类）

这份指南写给**第一次在 ThinkPad Z16 Gen 1 上装黑苹果、或者之前只折腾过 Intel 黑苹果的人类朋友**。我会尽量把每一步背后的“为什么”讲清楚，帮你避开我们踩过的所有深坑，从一台只有 Windows 的电脑，一直走到 **macOS Tahoe 26.7.3** 完整桌面（双显卡、Wi-Fi、蓝牙、四扬声器、内置麦克风、触控板、4K OLED 线性亮度调节全部可用，且系统盘 `/System` 保持 100% 原始封存只读）。

> **强烈建议：配合 AI 一起折腾！**
> 现代黑苹果（尤其是 AMD 笔记本 + macOS 26 Tahoe）涉及大量 ACPI、SMU、PCIe 与内核日志分析。靠人肉翻论坛效率极低，**强烈建议你开一台辅助电脑（Mac/Windows/Linux 均可），在上面用 Claude / Gemini / Codex / Cursor 等 AI 助手通过 SSH 连到 Z16 协同调试**。仓库根目录已经专门为 AI 写好了一份操作手册：**[`AI_GUIDE.md`](AI_GUIDE.md)**——你只要把那份文件直接喂给 AI，它就能立刻掌握这台机器的全部脾气和安全红线，不会把你的电脑搞砖。

---

## 第一章：先别急着动手——确认你的机器能不能用

黑苹果最容易浪费时间的错误，就是拿着不匹配的 EFI 硬开机。请先对照下面这张表确认你的硬件。

### 1.1 哪些机器可以直接用 / 改几行配置就能用？

| 你的机器配置 | 能不能用？ | 需要做什么准备？ |
| --- | --- | --- |
| **ThinkPad Z16 Gen 1 正式版**<br>Ryzen 7 PRO 6850H / Ryzen 9 PRO 6950H（8核16线程）+ 32GB 内存 + 4K OLED + RX 6500M | **直接可用** | 只需用 GenSMBIOS 替换你自己的三码（`MLB` / 序列号 / `SystemUUID` / `ROM`）。本方案就是在 Z16 Gen 1 工程机（`21D4FVT001`，8核 Rembrandt）上打通的，硅片、ACPI 拓扑与正式版一致。 |
| **ThinkPad Z16 Gen 1（Ryzen 5 PRO 6650H，6核12线程）** | **改配置可用** | 1. 在 `config.plist -> Kernel -> Patch` 里，把 3 条 `Force cpuid_cores_per_package` 补丁里的核心数从 **8 核（`08`）改成 6 核（`06`）**。<br>2. 如遇启动卡 CPU 拓扑，把 `SSDT-PLUG-ALT.aml` 精简为 12 线程（`0x00..0x0B`）。<br>3. 确认 660M 核显的 PCI Device ID 是否在 `RembrandtGPU` 匹配列表中。 |
| **16GB 内存版本** | **强烈建议微调** | 在 `boot-args` 里把 `rbgpuworkingsetmb=4096` 改成 **`rbgpuworkingsetmb=2048`**（甚至 `1536`）。4096 MB 是给 32GB 内存准备的，16GB 内存不改容易在开多应用时吃紧触发频繁 Swap。 |
| **无独显版本（纯 680M / 660M 核显，没有 RX 6500M）** | **直接可用，且更省电凉快** | 在 `config.plist -> Kernel -> Add` 中把 **`Navi24GPU-v0150.kext` 的 `Enabled` 设为 `false`** 即可。其他全部不变。 |
| **无触控屏版本** | **直接可用，且待机功耗更低** | **千万不要关掉 `VoodooI2C` 和 `VoodooI2CHID`！** Z16 的玻璃力反馈触控板（`ELAN06A1`）本身就走 `VoodooI2C`。无触控屏版本少了 `WACF2200` 轮询开销，待机反而更省电。 |
| **1920×1200（FHD+）IPS 雾面屏版本（非 4K OLED）** | **可用（亮度需实测）** | 亮机和加速没有问题；如果你不需要 2x HiDPI 缩放，可以从 `boot-args` 中去掉 `-rbgpufbhidpi`。注意：11-bit eDP AUX DPCD 线性亮度是针对 4K OLED 面板实现的，FHD+ IPS 面板大多走 PWM，亮度调节表现可能需要根据实机情况测试。 |
| **Intel 处理器机型（i5/i7，如 X1 Carbon、T14、P16 等）** | **绝对不能用** | 本 EFI 里的 AMD Vanilla 内核补丁、`RembrandtGPU`、`AmdAcpDmic`、`Z16BootCap.efi` 全是 AMD Ryzen 6000（Rembrandt）专属。而且 Intel 11 代及以后的核显在 macOS 下本身就不受支持。 |
| **其他品牌的 AMD 6000 系笔记本（6800H / 6800U）** | **仅供模块参考，不要整包照抄** | 必须移除所有 ThinkPad Z16 专属项（`SSDT-FAN-LVL5`、`SSDT-ThinkPad`、`ReYogaSMC`、`CirrusAudioFixup`、`ECEnabler`、`alcid=11` 等）。可跨机参考的通用模块是：`RembrandtGPU`/`RBAMDFramebuffer`、`AmdAcpDmic`（若同样是 ACP 6.0 PDM 麦）、`QwzWifi`/`QwzAirport`（若是 WCN6855 网卡）以及 `Z16BootCap.efi`（Rembrandt SMU）。 |

### 1.2 装机前必须提前接受的“已知局限”

别等装完了才发现自己最需要的功能用不了，请先确认下面这些限制你能否接受：

1. **外接显示器（Type-C 转 HDMI / DP 拓展坞）暂未打通**：我们已经在实机上验证过 Type-C 接口的 DP Alt Mode 硬件热插拔信号（`HPD4`）是正常的，但目前 `RBAMDFramebuffer` 只驱动了内置 eDP 屏幕（Pipe 0），外接屏幕不会亮。如果你急需外接 4K60 显示器，目前的稳定替代方案是使用 **DisplayLink USB 3.2 拓展坞/转接头**。
2. **雷电 4 / USB4 高速隧道不支持**：macOS x86_64 没有 AMD Rembrandt USB4 Host Router（`NHI0` / `NHI1`）的驱动。但**所有 Type-C 口的 USB 3.2 高速数据传输、USB-PD 充电都是完全正常的**。
3. **无 AirDrop / 隔空投送 / 接力 / 通用控制**：高通 WCN6855 固件没有苹果私有 AWDL 协议。
4. **不支持指纹识别（Goodix）和红外人脸（IR）**：macOS 的 Touch ID 仅限苹果自研芯片/T2，普通 RGB 摄像头是正常的。
5. **不支持夜览（Night Shift）与原彩显示（True Tone）**：自定义 eDP 帧缓冲路径的常规限制。
6. **部分动态壁纸有轻微花块**：Sequoia / Macintosh 等动态壁纸在 680M Metal 着色器下偶发暗块，换静态壁纸即可彻底消除，不影响视频播放和日常应用。
7. **S0ix 现代待机不可用**：尽量关闭自动睡眠（防止睡死），或在 BIOS 支持的情况下使用 S3。

---

## 第二章：装前准备与保命习惯（最容易翻车的地方）

### 2.1 你需要准备的工具
- **一个 16GB 或以上的 U 盘**（用来放 OpenCore EFI 和 macOS 恢复镜像，**千万不要在装完前就删掉这个 U 盘，它是你的救命稻草**）。
- **另一台电脑（强烈推荐）**：用来下载镜像、改 `config.plist`，更重要的是装好系统后用它通过 SSH + AI 帮你远程调试。
- **有线网络或手机 USB 共享网络（仅安装阶段备用）**：虽然本 EFI 已经内置了高通 WCN6855 Wi-Fi 驱动，但在 macOS 恢复环境（Recovery）里，Wi-Fi 界面未必每次都能直接连上；准备一根 USB-C 网卡或支持 USB 共享网络的安卓手机（配合 HoRNDIS 或直接用免驱 USB 有线网卡）能省下大量麻烦。
- **备份重要数据 + 关闭 Windows BitLocker**：如果你打算和 Windows 11 装双系统，务必先在 Windows 里确认 BitLocker 已关闭（`manage-bde -status` 显示未加密），否则分区调整后 Windows 可能会要恢复密钥。

### 2.2 三条“保命铁律”（一定记住！）
1. **永远留一份 `config.stable.plist` 备份**：一旦你成功进了一次桌面，立刻把当前能正常进系统的 `EFI/OC/config.plist` 复制一份命名为 `config.stable.plist`（在 OpenCore 启动菜单按空格键可以看到它，或进 Windows/PE 把它改回 `config.plist` 就能秒救砖）。**绝对不要直接覆盖已知能进桌面的稳定配置！**
2. **永远不要动 `/System` 分区**：macOS 26 Tahoe 启用了严格的系统卷签名封存（SSV）。本方案不需要关闭 SSV、不需要 OCLP Root Patch，所有系统级外置驱动只放在 `/Library/Extensions/`，系统盘 100% 干净，日后维护风险极低。
3. **每次修改 `config.plist` 后必须跑校验**：不要手动用记事本乱改 plist。改完后一定要用 `plutil -lint`（macOS）和 OpenCore 自带的 `ocvalidate` 检查，确保 **0 报错**再重启。

---

## 第三章：从零开始制作安装 U 盘与配置 EFI

### 步骤 1：获取 macOS Tahoe 恢复镜像（Online Recovery）
在 AMD 笔记本上，某些离线完整安装镜像在安装阶段容易触发 `AccelerateCrypto_SHA1_compress_AVX2` 崩溃，**最稳妥的方式是使用 OpenCore 官方的 `macrecovery.py` 下载在线恢复镜像（`com.apple.recovery.boot`）**。

1. 从 [Acidanthera/OpenCorePkg](https://github.com/acidanthera/OpenCorePkg/releases) 下载对应版本（1.0.8），找到 `Utilities/macrecovery/macrecovery.py`。
2. 在终端运行 `macrecovery.py` 下载 macOS Tahoe 恢复镜像（`BaseSystem.dmg` 与 `BaseSystem.chunklist`），得到 `com.apple.recovery.boot` 文件夹。
3. 把 U 盘格式化为 **GPT 分区表 + FAT32（或 ExFAT，EFI 分区必须 FAT32）**，最简单的方法是：
   - 分区 1（或整个 U 盘格式化为 FAT32，盘符 `OPENCORE`）：根目录放入 **`EFI/`** 文件夹和 **`com.apple.recovery.boot/`** 文件夹。

### 步骤 2：准备本方案的 EFI 并生成专属 SMBIOS 三码
**千万不要直接用别人公开的序列号登录 Apple ID！**

1. 将本仓库发布的 `EFI/` 目录复制到 U 盘根目录。
2. 下载 [GenSMBIOS](https://github.com/corpnewt/GenSMBIOS)，选择生成 **`MacBookPro16,2`** 的三码。
3. 用 [ProperTree](https://github.com/corpnewt/ProperTree) 或 `OpenCore Configurator` 打开 `EFI/OC/config.plist`，填入 `PlatformInfo -> Generic` 下的四个字段：
   - `MLB`（主板序列号）
   - `SystemSerialNumber`（机器序列号）
   - `SystemUUID`（系统 UUID）
   - `ROM`（填入你网卡的 6 字节 MAC 地址，或者保持 6 字节合法随机十六进制）

### 步骤 3：按你的硬件差异微调 `config.plist`
回到第一章的表格，检查这几项是否需要改：
- **你是 6 核 Ryzen 5 PRO 6650H**：在 `Kernel -> Patch` 中找到 3 条注释为 `Force cpuid_cores_per_package` 的补丁，将 `Replace` 里代表核心数的字节从 `08` 改为 `06`。
- **你是 16GB 内存**：在 `NVRAM -> Add -> 7C436110-AB2A-4BBB-A880-FE41995C9F82 -> boot-args` 中，把 `rbgpuworkingsetmb=4096` 改为 `rbgpuworkingsetmb=2048`。
- **你没有 RX 6500M 独显**：在 `Kernel -> Add` 中找到 `Navi24GPU-v0150.kext`，将 `Enabled` 改为 `false`。
- **首次安装（极简稳妥策略）**：如果你在安装器阶段遇到显卡或独显加载慢、卡进度条，可以在**安装阶段临时关闭** `RembrandtGPU-opt8.kext` 和 `Navi24GPU-v0150.kext`（先用无加速模式把系统装完进桌面），进桌面后再打开它们。

### 步骤 4：验证 `config.plist`
用 OpenCore 工具包里的 `ocvalidate` 验证你的配置文件：
```bash
./ocvalidate /path/to/EFI/OC/config.plist
```
看到 **`Completed validating ... No issues found`** 才能拔 U 盘。

---

## 第四章：BIOS 设置与双系统分区

### 4.1 ThinkPad Z16 Gen 1 BIOS 设置
开机狂按 **`F1`** 进入 BIOS，确认以下选项：
- `Security -> Secure Boot`：**Disabled**（必须关闭，否则 OpenCore 无法引导）
- `Security -> Security Chip / Microsoft Pluton`：**Disabled**（建议关闭，避免干扰 TPM/ACPI）
- `Config -> Power -> Sleep State`：如果 BIOS 里有 `Linux S3` 选项就选 `Linux S3`；如果只有 Windows Modern Standby（S0ix）就保持默认，进系统后关闭自动睡眠即可。
- `Startup -> Boot Order Lock`：Disabled。
- 按 **`F10`** 保存退出。

### 4.2 给 macOS 腾出硬盘空间（双系统）
如果你要保留 Windows 11：
1. 在 Windows 里右键“开始”菜单 -> **磁盘管理**。
2. 右键 C 盘 -> **压缩卷**，至少分出 **100 GB**（推荐 150–250 GB）未分配空间。
3. **不要在 Windows 里新建分区或格式化**，就让它保持“未分配”状态。
4. 检查原有 EFI 分区（ESP）大小：ThinkPad 原厂 EFI 分区通常是 **260 MB**，空间完全足够同时放 Windows 和 OpenCore。

---

## 第五章：引导安装 macOS Tahoe

1. 插上制作好的 U 盘，开机狂按 **`F12`** 进入启动菜单，选择你的 U 盘。
2. 在 OpenCore 启动菜单中选择 **`OPENCORE (dmg)`**（在线恢复镜像）。
3. 屏幕会滚动大量白字（`-v` 啰嗦模式，这是正常的，用来方便排障）。第一次加载可能需要 1–2 分钟。
   - **开机风扇与温度提示**：本 EFI 已内置 `Z16BootCap.efi`（开机阶段把 CPU 锁在 35W / 80°C）和 `SSDT-FAN-LVL5.aml`（强制风扇保持在安全转速），防止开机阶段过热撞 100°C。如果某些正式版 BIOS 与 `Z16BootCap.efi` 不兼容导致黑屏，可以在 `config.plist -> UEFI -> Drivers` 中临时禁用它。
4. 进入 macOS 恢复界面后：
   - 打开 **磁盘工具（Disk Utility）** -> 左上角“显示”选 **显示所有设备**。
   - 找到你刚才留出的空闲空间（或新建分区），抹掉为 **APFS** 格式，命名如 `macOS`。
   - 退出磁盘工具，确认右上角或终端网络已连通。
   - 选择 **重新安装 macOS Tahoe**，目标盘选刚才创建的 `macOS`。
5. 安装过程会自动重启 2–3 次：
   - 每次重启时请确保从 OpenCore 引导，OpenCore 会自动选中 `macOS Installer`，最后阶段变成你命名的 `macOS`。
   - 完成开机向导，顺利进入 macOS 桌面！

---

## 第六章：进系统后的收尾工作（把体验拉满）

进到桌面后，此时你的 680M 核显加速、RX 6500M 独显、Wi-Fi、蓝牙、四扬声器、触控板、电池都已经从 EFI 自动工作了。接下来只需要做 4 件事：

### 6.1 安装 `/Library/Extensions/` 里的两个关键驱动
为了保持 `/System` 100% 原始封存，有两个需要绑定系统框架的驱动放在 `/Library/Extensions/`：
- **`RBAMDFramebuffer.kext` (v0.1.2)**：提供 4K OLED 原生 11-bit（`0..2047`）线性亮度调节。
- **`AmdAcpDmic.kext` (v0.1.1)**：提供 AMD ACP 6.0 内置阵列麦克风原生录音。

在 macOS 终端执行：
```bash
sudo cp -R RBAMDFramebuffer.kext AmdAcpDmic.kext /Library/Extensions/
sudo chown -R root:wheel /Library/Extensions/RBAMDFramebuffer.kext /Library/Extensions/AmdAcpDmic.kext
sudo chmod -R 755 /Library/Extensions/RBAMDFramebuffer.kext /Library/Extensions/AmdAcpDmic.kext
sudo kmutil install --update-all --check-rebuild
```
系统会弹窗提示有新的系统扩展需要批准：打开 **系统设置 -> 隐私与安全性**，滑到最下面点 **允许**，按提示输入密码并重启。

### 6.2 把 EFI 迁移到内置硬盘（摆脱 U 盘）
确认从 U 盘能稳定进系统、且所有核心硬件正常后：
1. 在 macOS 终端查看硬盘 EFI 分区（通常是 `/dev/disk0s1`）：
   ```bash
   diskutil list
   sudo diskutil mount /dev/disk0s1
   ```
2. 把 U 盘里的 `EFI/OC` 和 `EFI/BOOT` 复制到硬盘 EFI 分区的 `EFI/` 目录下（**注意：千万不要删除硬盘 EFI 分区里原有的 `EFI/Microsoft` 文件夹，那是 Windows 的引导！**）。
3. 顺手在硬盘 `EFI/OC/` 里留一份 `config.stable.plist` 备份。
4. **重启前务必先卸载 EFI 分区**，防止 FAT32 目录损坏：
   ```bash
   diskutil unmount /dev/disk0s1
   ```
   确认输出 `Volume ... unmounted` 后再重启。

### 6.3 （可选）安装 `z16-fand` 动态风扇曲线
如果不装 `z16-fand`，`SSDT-FAN-LVL5.aml` 会让风扇固定在 5 档保底（很安全，但待机有点吵）。安装本仓库附带的 `z16-fand` 守护进程后，风扇会根据 CPU 实时温度平滑调速，日常轻办公会安静很多。

### 6.4 开启 SSH（为了后续用 AI 调试）
打开 **系统设置 -> 通用 -> 共享 -> 远程登录（Remote Login）**，把开关打开，记下你的局域网 IP 和用户名。

---

## 第七章：强烈推荐的“AI 协同调试”工作流

折腾黑苹果最痛苦的不是改代码，而是“改完黑屏不知道卡在哪、查日志眼花缭乱、一不小心把稳定 EFI 改坏”。用 **另一台电脑 + SSH + AI** 能把痛苦降到 10% 以下：

### 7.1 怎么搭建 AI 调试环境
1. 在你的另一台辅助电脑（Mac/Windows/Linux）上安装任意支持本地终端工具的 AI 助手（Claude Code、Gemini CLI、Codex、Cursor 等）。
2. 在辅助电脑上配置好到 Z16 macOS（以及 Z16 Windows，方便黑屏时切回 Windows 救砖）的免密 SSH。
3. 把本仓库克隆到辅助电脑上，**第一句话直接让 AI 阅读根目录的 [`AI_GUIDE.md`](AI_GUIDE.md)**。

### 7.2 怎么给 AI 下指令（抄作业模板）
- **首次适配你的机器（比如你是 6 核 16G 无独显）**：
  > “请先完整阅读 `AI_GUIDE.md`。我的机器是 ThinkPad Z16 Gen 1，Ryzen 5 PRO 6650H（6核）、16GB 内存、无 RX 6500M 独显、1080P IPS 屏。请帮我基于仓库里的 `config.plist` 生成一份适配我机器的配置，并用 `ocvalidate` 验证通过，同时告诉我每一处改动的原因。”
- **开机卡住或某个硬件不工作**：
  > “我重启后卡在屏幕最后几行（附照片或日志）。请按 `AI_GUIDE.md` 的排障流程，先通过 SSH 收集 `ioreg`、`kmutil` 和 `/usr/bin/log show` 诊断信息，定位原因后再给我修改方案。严禁动 `config.stable.plist`。”
- **日常重启技巧（重要！）**：
  - 在 macOS 里，苹果菜单的常规“重新启动”（`shutdown -r now`）在极少数情况下会破坏 680M 显卡的 DCN 状态，导致下次热重启停在控制台。如果你遇到热重启卡控制台，**长按电源键断电冷启**即可恢复；平时在终端里用 `sync && sudo /sbin/reboot -q` 可以 100% 稳定热重启直进桌面。

### 7.3 万一改坏进不去系统怎么办（30 秒救砖）
1. **方法 A（最快）**：插上你的应急 U 盘，按 `F12` 从 U 盘引导进系统，把硬盘里的 `config.stable.plist` 覆盖回 `config.plist`。
2. **方法 B（有 Windows 双系统）**：在 OpenCore 菜单选 Windows 11 进系统，用管理员命令行挂载 ESP（`mountvol S: /S`），把 `S:\EFI\OC\config.stable.plist` 复制覆盖 `S:\EFI\OC\config.plist`，重启即恢复。

祝你一次点亮，享受丝滑的 ThinkPad Z16 黑苹果！
