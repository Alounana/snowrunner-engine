# SnowRunner `SR_Engine` & `SRConfig`

> [中文](README.md) | **English** · [Third-Party Notices & Credits](THIRD_PARTY_NOTICES.md) · [License (GPL-3.0)](LICENSE)

An open-source native extension engine (`SR_Engine.asi`) and offline configuration/management utility (`SRConfig.exe`) for **SnowRunner (Windows Steam)**.

`SR_Engine` unifies high-frequency physics fixes (`240Hz`), driving/suspension/drivetrain/recovery improvements (`SR_Tweaks`), and co-op synchronization fixes (`SR_Coop`) into a single native x86-64 microkernel, paired with an offline WPF management tool (`SRConfig`).

---

## Feature Highlights

### 1. `240Hz` — High-Frequency Physics & Substance Fixes
- **Decoupled Physics Tick Rate**: Supports `60–360 Hz` physics stepping (default `240 Hz`) with consistent step scaling to reduce frame-rate dependency.
- **Mud, Water & Winch Corrections**: Independent toggles for mud/water drag & buoyancy, frame-rate-independent wheel digging (`WheelDigFpsFix`), and winch pull/reel speed control.
- **Breakable Ice & Deferred Terrain Restore**: Ice load/grounding assistance (`IceLoadAssist` / `IceGroundAssist`) and deferred terrain restoration after leaving a tile by `100 m` (`IceTerrainRestore`).
- **Camera Smoothing & Foliage Fixes**: Separate smoothing for cockpit/follow cameras and mitigation for abnormal plant/breakable impact impulses.

### 2. `SR_Tweaks` — Suspension, Drivetrain, Handling & Quality-of-Life
- **Dynamic Suspension & Chassis Control**: Force-driven paired-impulse damping (`SuspDynamic` / `SuspForce`), split compression/rebound curves, hydraulic bump stops, viscoelastic frame torsion control (`FrameDynamic`), skyhook damping, and terrain leveling assist.
- **Drivetrain & High-Speed Handling**: High-speed chassis "phantom thrust" mitigation (`ChassisPushFix` / `PushShare`), real velocity-squared aerodynamic road load (`RoadLoad`), smart automatic shifting (`SmartAutoShift`), all-gear per-wheel governor (`AllGearGovernor`), automatic AWD (`AutoAWD`), and corner lateral slip relief (`CornerSlip`).
- **Cargo-Preserving Recovery & Hauling QoL**: Keep packed cargo/logs on the truck when recovering to the garage (`RecoverKeepCargo`) and leave unpacked cargo on the ground instead of deleting it (`RecoverKeepUnpackedCargo`); configurable tilt unpack/stall angles, trailer overload auto-detach fix, semi-trailer saddle assist, smart quick winch, and towed-vehicle assist.
- **Impact & Physics Stability**: Debris impact spike suppression (`DebrisImpactFix`), duplicate batch damage filtering, impact bounce reshaping (`ImpactReshape`), realistic rut depth limiting (`SoilRutLimit`), and extended physics sleep/wake radius.

### 3. `SR_Coop` — Co-op Netcode & Synchronization Fixes
- Co-op sync corrections (`CoopNetFix` / `CoopSyncFix`) and progressive convergence guard against abrupt hard teleports (`CoopStrictTeleport`).
- Strict local-vs-remote vehicle separation so local physics tweaks automatically skip remote interpolated vehicles.

### 4. `SRConfig` — Offline Configuration, Deployment & Rescue Utility
- **Simple & Detailed Modes**: Preset-based plain-language tuning alongside full per-key editing, live search, diff preview, and automatic backups while preserving user comments and unknown keys.
- **Safe Installation & Coexistence**: Trial-load detection for existing ASI/DLL hosts, built-in `version.dll` (plus `dinput8.dll` / `hid.dll` / `iphlpapi.dll` coexistence entries), local updates, one-click repair, engine pause/resume, and data-preserving uninstall.
- **Runtime Monitor & `[666]` Rescue**: Heartbeat/conflict observation, `Ctrl+F12` blackbox diagnostic snapshots, and non-destructive default overrides for troubleshooting.

---

## Installation & Compatibility

- **Supported Platform**: Windows Steam edition of SnowRunner only (Epic / Microsoft Store / Xbox editions are not currently supported). Back up your saves before testing.
- **Release Packaging & Runtime Requirement**: Official releases are distributed as the **framework-dependent edition (~3.3 MiB)** without a bundled runtime. `SRConfig.exe` requires **.NET 9 Desktop Runtime (x64)**; `SR_Engine.asi` itself is pure native C/ASM with zero .NET dependency.
- **Download**: Grab the latest release archive from [Releases](https://github.com/Alounana/snowrunner-engine/releases), extract it **outside** the game folder, exit the game completely, and launch `SRConfig.exe` to install.
- **Coexistence Notes**:
  - **With Next Gen Gameplay**: Set `SuspDynamic=0`, `FrameDynamic=0`, and `FrameTorsionDamping=0.0` in `SR_Tweaks.ini` to avoid conflicting suspension/frame controllers.
  - **With CargoStrap**: Set `RecoverKeepCargo=0` in `SR_Tweaks.ini` if you prefer CargoStrap to handle recovery cargo retention.

### Default In-Game Hotkeys (Foreground Window Only)

| Hotkey | Action |
|---|---|
| `Ctrl+F8` | Live A/B toggle for `SR_Coop` |
| `Ctrl+F9` | Hot-reload module `.ini` files |
| `Ctrl+F10` | Live A/B toggle for `240Hz` (configured rate vs stock `60Hz`) |
| `Ctrl+F11` | Live A/B toggle for `SR_Tweaks` |
| `Ctrl+F12` | Export physics blackbox & co-op diagnostic snapshot |

---

## Building from Source

### Prerequisites
- **Native Engine (`SR_Engine.asi` & proxies)**: Zig `0.14.1` (`x86_64-windows-gnu`) + Python 3.10+
- **Frontend (`SRConfig.exe`)**: .NET 9.0 Windows SDK + Python 3.10+

### Commands
```powershell
# Build native engine, standalone modules, and proxy loaders
.\build.ps1

# Build SRConfig desktop utility
dotnet build tools\config_ui\App
```

---

## Acknowledgements & Credits

Heartfelt thanks to the SnowRunner modding community authors whose ideas and open-source work inspired and informed parts of this project:

### CargoStrap — `belovleo`
- Profile: [https://mod.io/g/snowrunner/u/belovleo](https://mod.io/g/snowrunner/u/belovleo)
- **Inspiration Credit**: `CargoStrap` sparked the realization that a vehicle can keep its cargo when recovering to the garage, inspiring `SR_Engine`'s `RecoverKeepCargo` and `RecoverKeepUnpackedCargo` features. Implemented independently in clean-room form via native SSL VM hooks in [`src/tweaks/features/damage_recover.c`](src/tweaks/features/damage_recover.c) with no code or binary material from CargoStrap.

### Next Gen Gameplay — `andizla` (`thereal10`)
- Repository: [https://github.com/andizla/snowrunner-dashboard](https://github.com/andizla/snowrunner-dashboard)
- License: **GNU General Public License v3.0 (`GPL-3.0-only`)**
- **Design & Implementation Reference**: `SR_Engine` draws from and adapts ideas from `Next Gen Gameplay` in two key areas, modified and extended for multi-Hz (`60–360 Hz`) operation and `SR_Engine`'s microkernel architecture:
  1. **Suspension & Chassis Redesign**: Velocity-dependent damping curves, progressive spring shaping, travel damping zones, bump-stop buffering, preload, and frame control ([`src/tweaks/features/susp_core.c`](src/tweaks/features/susp_core.c), [`src/tweaks/features/susp_rally.c`](src/tweaks/features/susp_rally.c), [`src/tweaks/features/frame_skyhook.c`](src/tweaks/features/frame_skyhook.c), [`src/tweaks/features/level_assist.c`](src/tweaks/features/level_assist.c), [`src/tweaks/features/ride_response.c`](src/tweaks/features/ride_response.c), [`src/tweaks/physics_math.c`](src/tweaks/physics_math.c)).
  2. **High-Speed Chassis "Phantom Thrust" Mitigation & Drivetrain Aids**: Chassis-vs-wheel impulse split mitigation (`ChassisPushFix` / `PushShare`), aerodynamic road load (`RoadLoad`), and low-range wheel speed limiting (`WheelCap` / `LowRangeSlip`) ([`src/tweaks/caves.S`](src/tweaks/caves.S), [`src/tweaks/emit_txn.c`](src/tweaks/emit_txn.c), [`src/tweaks/features/engine_brake.c`](src/tweaks/features/engine_brake.c), [`src/tweaks/physics_math.c`](src/tweaks/physics_math.c)).

### Third-Party Components
- The optional bundled generic ASI loader uses **Ultimate ASI Loader** and its upstream components. Full license texts and notices are listed in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) and [`third_party/asi_loader/NOTICES.txt`](third_party/asi_loader/NOTICES.txt).

---

## License & Disclaimer

- This project is distributed under the **GNU General Public License v3.0 (GPL-3.0)** — see [`LICENSE`](LICENSE). Source files referencing or adapting concepts from `Next Gen Gameplay` (`GPL-3.0-only`) carry prominent GPL-3.0 headers, upstream attribution, and modification notices in compliance with GPL-3.0 §5(a).
- **SnowRunner** is a game by Saber Interactive and Focus Entertainment. This project is an unofficial community tool, is not affiliated with Saber Interactive or Focus Entertainment, and contains no game files.
