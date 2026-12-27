# SnowRunner `SR_Engine` & `SRConfig`

> **中文** | [English](README.en.md) · [玩家指南](docs/player/玩家指南.md) · [安装与恢复](docs/player/安装与恢复.md) · [更新说明](docs/player/更新说明.md) · [反馈与隐私](docs/player/反馈与隐私.md) · [第三方许可与致谢](THIRD_PARTY_NOTICES.md)

面向 **Windows Steam 版《雪地奔驰》（SnowRunner）** 的开源原生扩展引擎与离线配置管理终端。
将高频物理步进修复（`240Hz`）、车辆操控与悬挂/传动体验增强（`SR_Tweaks`）以及联机同步修复（`SR_Coop`）整合为单一原生微内核 **`SR_Engine.asi`**，配套零联网、可审计的图形配置与管理终端 **`SRConfig.exe`**。

> **English Summary** — Open-source native extension engine (`SR_Engine.asi`) and offline configuration/management utility (`SRConfig.exe`) for **SnowRunner (Windows Steam)**, combining high-frequency physics (`240Hz`), driving/suspension/drivetrain/recovery improvements (`SR_Tweaks`), and co-op sync fixes (`SR_Coop`). Licensed under **GNU GPL v3.0** ([`LICENSE`](LICENSE)). See [`README.en.md`](README.en.md) for the full English documentation and [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for attributions and licenses.

---

## 核心特性

### 1. `240Hz` — 高频物理步进与介质补正
- **物理步频解耦**：支持 `60–360 Hz` 物理步进（默认 `240 Hz`），在更高物理步频下保持时间步缩放一致，减少帧率依赖。
- **介质与绞盘补正**：针对高频下的泥雪交互、水阻浮力、车轮挖地帧率依赖（`WheelDigFpsFix`）与绞盘拉力/收绳速度提供独立开关补正。
- **易碎冰面与离场复原**：支持冰面载荷补计（`IceLoadAssist`）、接地补标（`IceGroundAssist`）以及车队离开地块 `100 m` 后的地形延迟复原（`IceTerrainRestore`）。
- **相机平滑与植物碰撞修复**：支持驾驶室/跟随镜头平滑及植物/可破坏物异常冲量抑制。

### 2. `SR_Tweaks` — 悬挂、传动、操控与拉货体验增强
- **动态悬挂与车身控制**：力驱动成对阻尼悬挂（`SuspDynamic` / `SuspForce`）、压缩/回弹独立阻尼曲线、末端液压缓冲、粘弹车架扭转控制（`FrameDynamic`）、天棚阻尼与坡面摆平辅助。
- **传动与高速操控**：高速底盘“幽灵推力”抑制（`ChassisPushFix` / `PushShare`）、真实空气阻力（`RoadLoad`）、智能自动挡（`SmartAutoShift`）、全挡位逐轮调速（`AllGearGovernor`）、自动四驱（`AutoAWD`）与高速过弯横向泄力（`CornerSlip`）。
- **复原留货与拉货便利**：车辆复原回城时保留已打包货物/原木随车带回（`RecoverKeepCargo`）、未打包散货保留于原地（`RecoverKeepUnpackedCargo`）；可调侧倾解包/熄火倾角、半挂过载防自动脱挂、半挂鞍座防翘头（`SaddleAssist`）、智能快速绞盘与被拖车助力循迹。
- **碰撞与物理稳态**：碎石树枝异常伤害抑制（`DebrisImpactFix`）、同批重复扣血过滤、碰撞回弹整形（`ImpactReshape`）、浅辙限制（`SoilRutLimit`）与防过早物理休眠悬空。

### 3. `SR_Coop` — 联机网络与同步稳定性修复
- 联机网络同步补正（`CoopNetFix` / `CoopSyncFix`）与渐进纠偏防硬瞬移（`CoopStrictTeleport`）。
- 严格区分本地主控车与远端插值车，所有本地增强钩子自动跳过远端玩家车辆；联机模式下高风险单机辅助自动让出。

### 4. `SRConfig` — 离线配置、安装管理与应急救援终端
- **双模式配置编辑**：提供「简洁版」（预设档位 + 白话说明）与「详细版」（逐键参数 + 实时搜索 + 差异预览 + 自动备份），保留用户注释与未知键。
- **安全安装与共存**：支持试加载识别已有宿主、默认自有 `version.dll`（或共存备选 `dinput8.dll` / `hid.dll` / `iphlpapi.dll`）、本地更新、一键修复、停用/恢复与无损保留数据的卸载。
- **运行监测与 `[666]` 紧急救援**：实时查看心跳与冲突观测，支持游戏内 `Ctrl+F12` 手动导出黑匣子诊断切片，遇异常可一键切入标准/保守覆盖而不破坏个人 INI。

---

## 快速安装与使用

> 仅支持 **Windows Steam 版 SnowRunner**（暂不支持 Epic / Microsoft Store / Xbox 版）。首次进图前请务必备份存档。

1. 前往本仓库 [Releases](https://github.com/Alounana/snowrunner-engine/releases) 下载发行包（默认提供**框架依赖版，约 3.3 MiB**，不含内置 .NET 运行时），**在游戏目录外完整解压**。
2. 安装微软官方 **.NET 9 Desktop Runtime (x64)**（因发行包为框架依赖版，仅图形终端 `SRConfig.exe` 需要该运行时；游戏内原生引擎 `SR_Engine.asi` 为纯原生代码，不依赖 .NET）。
3. **完全退出游戏**，运行解压目录内的 `SRConfig.exe` → 右上角进入「设置终端」→「安装插件」，核对目标 `Sources\Bin` 与预演清单后确认。
4. 也可查看详细文档：
   - [安装、升级、冲突与卸载](docs/player/安装与恢复.md)
   - [玩家指南与常用开关速查](docs/player/玩家指南.md)
   - [离线安装说明.txt](安装说明.txt)
   - [更新说明](docs/player/更新说明.md)
   - [问题反馈与日志脱敏](docs/player/反馈与隐私.md)

### 游戏内默认热键（仅游戏前台响应）

| 快捷键 | 功能 |
|---|---|
| `Ctrl+F8` | `SR_Coop` 一键热切 A/B 对比 |
| `Ctrl+F9` | 全模块 `.ini` 配置热重载 |
| `Ctrl+F10` | `240Hz`（当前步频 vs 原版 `60Hz`）一键热切 |
| `Ctrl+F11` | `SR_Tweaks` 一键热切 A/B 对比 |
| `Ctrl+F12` | 手动导出物理黑匣子与联机诊断快照 |

### 与其他社区模组共存提示
- **与 Next Gen Gameplay 共存**：请在 `SR_Tweaks.ini` 中设置 `SuspDynamic=0`、`FrameDynamic=0`、`FrameTorsionDamping=0.0`，避免动态悬挂与车架控制叠加冲突。
- **与 CargoStrap 共存**：建议在 `SR_Tweaks.ini` 中设置 `RecoverKeepCargo=0`，由其中一方统一接管复原留货逻辑。
- 如目录已有其他加载入口（如 `dinput8.dll`、`version.dll`、`powrprof.dll`），请通过 `SRConfig` 试加载复用宿主或选用空闲自有入口共存，切勿直接覆盖原宿主。

---

## 从源码构建

### 环境依赖
- **引擎本体（C11 + x86-64 GAS）**：Zig `0.14.1`（`x86_64-windows-gnu`）+ Python 3.10+
- **配置终端 `SRConfig`（C# WPF）**：.NET 9.0 Windows SDK + Python 3.10+

### 编译命令
```powershell
# 1. 编译原生引擎（SR_Engine.asi、独立模块及代理载荷）
.\build.ps1

# 2. 编译 SRConfig 配置管理终端
dotnet build tools\config_ui\App
```

---

## 致谢与灵感来源 / Acknowledgements

本项目的发展离不开雪地奔驰模组社区前辈的宝贵灵感与开源贡献，在此致以最诚挚的感谢：

### CargoStrap — `belovleo`
- 作者主页：[https://mod.io/g/snowrunner/u/belovleo](https://mod.io/g/snowrunner/u/belovleo)
- **感谢说明**：`CargoStrap` 插件让我意识到**车辆在复原回城（车库）时可以保留车上货物**，直接启发了本项目的 `RecoverKeepCargo` 与 `RecoverKeepUnpackedCargo` 功能。本项目的对应功能位于 [`src/tweaks/features/damage_recover.c`](src/tweaks/features/damage_recover.c)，采用洁净室方式基于游戏原生脚本虚拟机接口独立实现，不包含 `CargoStrap` 的任何源码或二进制文件。

### Next Gen Gameplay — `andizla` (`thereal10`)
- 开源仓库：[https://github.com/andizla/snowrunner-dashboard](https://github.com/andizla/snowrunner-dashboard)
- 开源协议：**GNU General Public License v3.0 (`GPL-3.0-only`)**
- **感谢与借鉴说明**：本项目在以下核心机制上借鉴了 `Next Gen Gameplay` 的优秀设计与实现思路，并在 `SR_Engine` 中面向多步频（`60–360 Hz`）与原生微内核架构进行了适配与扩展：
  1. **动态悬挂与车架改造体系**：高低速阻尼曲线、渐进弹簧、行程分区阻尼、底限位缓冲、预载与车架控制（对应源码：[`src/tweaks/features/susp_core.c`](src/tweaks/features/susp_core.c)、[`src/tweaks/features/susp_rally.c`](src/tweaks/features/susp_rally.c)、[`src/tweaks/features/frame_skyhook.c`](src/tweaks/features/frame_skyhook.c)、[`src/tweaks/features/level_assist.c`](src/tweaks/features/level_assist.c)、[`src/tweaks/features/ride_response.c`](src/tweaks/features/ride_response.c)、[`src/tweaks/physics_math.c`](src/tweaks/physics_math.c)）。
  2. **高速底盘“幽灵推力”解决与传动辅助**：高速底盘直推分流抑制（`ChassisPushFix` / `PushShare`）及空气阻力（`RoadLoad`）、低速挡轮速软上限（`WheelCap` / `LowRangeSlip`）思路（对应源码：[`src/tweaks/caves.S`](src/tweaks/caves.S)、[`src/tweaks/emit_txn.c`](src/tweaks/emit_txn.c)、[`src/tweaks/features/engine_brake.c`](src/tweaks/features/engine_brake.c)、[`src/tweaks/physics_math.c`](src/tweaks/physics_math.c)）。

### 其他第三方组件
- 随包可选通用加载器基于 **Ultimate ASI Loader** 及其依赖组件，详细版权与许可文本见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) 与 [`third_party/asi_loader/NOTICES.txt`](third_party/asi_loader/NOTICES.txt)。

---

## 开源许可与免责声明 / License & Disclaimer

- 本项目遵循 **GNU General Public License v3.0 (GPL-3.0)** 开源发布，完整许可条款见 [`LICENSE`](LICENSE)；涉及借鉴和改编 `Next Gen Gameplay`（`GPL-3.0-only`）的相关源码文件均已按 GPL-3.0 规则标注许可头、原作者来源与修改说明，第三方组件汇总见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。
- **SnowRunner（《雪地奔驰》）** 为 Saber Interactive 与 Focus Entertainment 的商标与作品。本项目为非官方社区开源工具，与游戏开发商及发行商无任何隶属关系，仓库内不包含任何游戏原版文件。
