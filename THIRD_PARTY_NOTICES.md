# Third-Party Notices & Acknowledgements / 第三方许可与致谢声明

`SR_Engine` and `SRConfig` are distributed under the **GNU General Public License v3.0 (GPL-3.0)** (see [`LICENSE`](LICENSE)).
This document records upstream open-source attributions, community inspiration credits, and third-party components bundled or referenced by this repository.

---

## 1. Next Gen Gameplay (`andizla/snowrunner-dashboard`)

- **Author**: `andizla` (`thereal10`)
- **Repository**: <https://github.com/andizla/snowrunner-dashboard>
- **License**: GNU General Public License v3.0 (`GPL-3.0-only`)

### Scope of Reference & Modification Notice (GPL-3.0 §5(a))

Portions of `SR_Tweaks` draw inspiration, design reference, and adapted physics concepts from **Next Gen Gameplay**, and have been substantially modified and extended for `SR_Engine` (multi-Hz `60–360 Hz` invariance, relocatable x86-64 code caves, force-driven paired-impulse damping, multiplayer remote-vehicle guards, and live hot-restore):

1. **Dynamic Suspension & Chassis Redesign**:
   - [`src/tweaks/features/susp_core.c`](src/tweaks/features/susp_core.c)
   - [`src/tweaks/features/susp_rally.c`](src/tweaks/features/susp_rally.c)
   - [`src/tweaks/features/frame_skyhook.c`](src/tweaks/features/frame_skyhook.c)
   - [`src/tweaks/features/level_assist.c`](src/tweaks/features/level_assist.c)
   - [`src/tweaks/features/ride_response.c`](src/tweaks/features/ride_response.c)
   - [`src/tweaks/physics_math.h`](src/tweaks/physics_math.h) & [`src/tweaks/physics_math.c`](src/tweaks/physics_math.c)
   - [`schema/tweaks/suspension.json`](schema/tweaks/suspension.json)
2. **High-Speed Chassis "Phantom Thrust" Mitigation & Drivetrain Aids (`PushShare`, `RoadLoad`, `WheelCap`, `TorqueConverter`)**:
   - [`src/tweaks/caves.S`](src/tweaks/caves.S) (`TWCAVE_PUSH_SHARE`)
   - [`src/tweaks/emit_txn.c`](src/tweaks/emit_txn.c) (`S_PUSH_SHARE` wiring)
   - [`src/tweaks/features/engine_brake.c`](src/tweaks/features/engine_brake.c) (`road_load_step`, `low_range_cap_step`)
   - [`src/tweaks/features/tire_gear_tc.c`](src/tweaks/features/tire_gear_tc.c) (`TorqueConverter` & `LowRangeCap` in `gear_params_hook`, `tc_load_step`)
   - [`src/tweaks/physics_math.h`](src/tweaks/physics_math.h) & [`src/tweaks/physics_math.c`](src/tweaks/physics_math.c) (`twk_math_tc_ratio`, `twk_math_road_load_accel`)
   - [`schema/tweaks/drivetrain.json`](schema/tweaks/drivetrain.json)

In accordance with `GPL-3.0-only`, all referenced files carry GPL-3.0 license headers, upstream credit, and modification notices, and the full corresponding source code is provided under GPL-3.0.

---

## 2. CargoStrap (`belovleo`)

- **Author**: `belovleo`
- **Profile**: <https://mod.io/g/snowrunner/u/belovleo>

### Inspiration Acknowledgement

Thank you to `belovleo` for **CargoStrap**, which sparked the idea that vehicles can retain cargo when recovering to the garage.
`SR_Engine`'s `RecoverKeepCargo` and `RecoverKeepUnpackedCargo` features in [`src/tweaks/features/damage_recover.c`](src/tweaks/features/damage_recover.c) (and [`schema/tweaks/damage_qol.json`](schema/tweaks/damage_qol.json)) are an independent clean-room implementation using native SnowRunner SSL VM frame inspection and hooks; no CargoStrap source code, data, or binary assets are copied or redistributed.

---

## 3. Non-Affiliation Notice

SnowRunner is developed by Saber Interactive and published by Focus Entertainment. This project is an independent community effort, is not affiliated with or endorsed by Saber Interactive or Focus Entertainment, and contains no game files or proprietary game assets.
