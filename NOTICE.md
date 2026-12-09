# Third-Party Licenses & Notices

This repository combines original from-scratch drivers, modified upstream forks, and unmodified third-party OpenCore/Hackintosh components. Each component remains governed by its own upstream license.

## 1. QwzWifi & QwzAirport (GPL-2.0-only + OpenBSD / BSD-4-Clause / APSL-2.0)

Derived from [f0xeri/qwz-macos](https://github.com/f0xeri/qwz-macos) (GPL-2.0-only), which incorporates:
- **OpenBSD** ([github.com/openbsd/src](https://github.com/openbsd/src)): `qwz(4)` (Stefan Sperling, derived from Linux `ath12k`), `net80211`, and crypto files (ISC, BSD-3-Clause-Clear, BSD-2/3-Clause, MIT, Public Domain, and three BSD-4-Clause files).
- **Mandatory BSD-4-Clause Acknowledgements**:
  - This product includes software developed by Jonathan Stone and Jason R. Thorpe for the NetBSD Project.
  - This product includes software developed by Charles Hannum.
- **laobamac/itlwm** ([github.com/laobamac/itlwm](https://github.com/laobamac/itlwm)) & **OpenIntelWireless/itlwm** ([github.com/OpenIntelWireless/itlwm](https://github.com/OpenIntelWireless/itlwm)) (GPL-2.0).
- **OpenIntelWireless/HeliPort** ([github.com/OpenIntelWireless/HeliPort](https://github.com/OpenIntelWireless/HeliPort)) (BSD-3-Clause).
- **Apple IO80211 interface headers** (APSL-2.0).
- **Qualcomm WCN6855 firmware** from `linux-firmware` (proprietary, redistributable): see `QUALCOMM_FIRMWARE_NOTICE.txt`.

## 2. Radeonized (`RembrandtGPU` & `RBAMDFramebuffer`)

Derived from [FranciumOS-org/Radeonized](https://github.com/FranciumOS-org/Radeonized) (base commit `6e659b4`).

## 3. Acidanthera Components (BSD-3-Clause)

- [OpenCorePkg](https://github.com/acidanthera/OpenCorePkg), [Lilu](https://github.com/acidanthera/Lilu), [VirtualSMC](https://github.com/acidanthera/VirtualSMC), [AppleALC](https://github.com/acidanthera/AppleALC), [BrcmPatchRAM / BlueToolFixup](https://github.com/acidanthera/BrcmPatchRAM), [NVMeFix](https://github.com/acidanthera/NVMeFix), [RestrictEvents](https://github.com/acidanthera/RestrictEvents), [VoodooPS2](https://github.com/acidanthera/VoodooPS2), [VoodooInput](https://github.com/acidanthera/VoodooInput).

## 4. Other Upstream Projects & Firmware

- [hoaug-tran/CirrusAudioFixup](https://github.com/hoaug-tran/CirrusAudioFixup)
- [hoaug-tran/VoodooI2C](https://github.com/hoaug-tran/VoodooI2C) & [VoodooI2C/VoodooGPIO](https://github.com/VoodooI2C/VoodooGPIO)
- [hoaug-tran/ReYogaSMC](https://github.com/hoaug-tran/ReYogaSMC) (fork of [zhen-zen/YogaSMC](https://github.com/zhen-zen/YogaSMC))
- [AMD-OSX/AMD_Vanilla](https://github.com/AMD-OSX/AMD_Vanilla)
- [trulyspinach/SMCAMDProcessor](https://github.com/trulyspinach/SMCAMDProcessor)
- [ChefKissInc/ForgedInvariant](https://github.com/ChefKissInc/ForgedInvariant) / [git.chefkiss.dev/AppleHax/ForgedInvariant](https://git.chefkiss.dev/AppleHax/ForgedInvariant) (ChefKiss Open Knowledge License v1)
- [1Revenger1/ECEnabler](https://github.com/1Revenger1/ECEnabler)
- [laobamac/SimpleHDA](https://github.com/laobamac/SimpleHDA)
- [USBToolBox](https://github.com/USBToolBox/tool)
- [FlyGoat/RyzenAdj](https://github.com/FlyGoat/RyzenAdj) (Rembrandt MP1 SMU mailbox protocol reference)
- **AMD `beige_goby_*` & Qualcomm `qca/` firmware blobs**: from [linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git), redistributed under their respective upstream firmware licenses.
