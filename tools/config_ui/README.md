# `SRConfig` 配置与管理终端架构手册

> 面向玩家的离线安装与日常操作见 [安装说明.txt](../../安装说明.txt) 与 [玩家指南](../../docs/player/玩家指南.md)；**全套构建与回归命令矩阵见 [TESTING.md](TESTING.md)**。

---

## 独立构建与字段兼容

以下命令均从 `插件工程/` 根目录执行（中间产物不用于实机）：

| 修改对象 | 所需输入与命令 |
|---|---|
| 前端 | Python、.NET 9 Windows SDK、Schema、`catalog/` 与仓内脚本；运行 `dotnet build tools/config_ui/App`（默认 INI 由 `gen_cfg` 生成至 `obj`，需试加载加 `-p:SRProbe=true` 与项目 Zig） |
| 引擎 | 项目 Zig、Python、原生源码、Schema 与 `catalog/`；运行 `.\build.ps1`（无需 WPF） |
| 字段契约 | 同步 Schema、单位规则与枚举表，分别按上两行重建；仅改显示文字无需重编引擎 |
| 完整包 | 通过门禁后运行 `python -W error tools/pack_release.py`（使用 `SRRelease` 构建，含探针并核对清单与实际引擎/代理/独立模块） |

- **`.srcfg` 静态契约（[EngineContract.cs](Core/EngineContract.cs)）**：只读解析引擎 PE 节，不执行引擎。当前声明格式 1、接口 1、救援 4、实时通信 `Ipc: 1`；构建号不同但接口与字段规则匹配即可编辑与离线更新，类型/范围/单位/枚举/默认值/条件变更限制对应字段，文件级约束变化限制该文件，新增未知键保留原行；纯语义变更若未体现在元数据须升接口版本。声明不能证明程序归属。
- **实时双向通道（[EngineIpcClient.cs](Core/EngineIpcClient.cs)）**：游戏运行期间通过本机 Named Pipe `\\.\pipe\SR_Engine.IPC.v1.<PID>`（`PIPE_REJECT_REMOTE_CLIENTS`，支持同用户跨 UAC 权限）以单行 JSON 请求-响应获取实时状态、触发 `[25]` 热重载、`[26]` 黑匣子抓拍与 `[666]` 救援热同步并即时返回确定回执与错误原因；`plugin_conflicts.jsonl` 专注事后审计与退游异常取证。
- **状态与并发解耦层（[WorkspaceSession.cs](Core/Workspace/WorkspaceSession.cs) / [OperationCoordinator.cs](Core/Workspace/OperationCoordinator.cs) / [WorkspaceController.cs](Core/Workspace/WorkspaceController.cs) / [IWorkspaceHost.cs](Core/Workspace/IWorkspaceHost.cs)）**：核心业务会话状态、锁态推导、独占写事务、可取消命名域只读查询、独立运行态通道（抓拍/重载/监测/外部配置同步及无轮询排空）与目标代次（`Epoch`）隔离均位于零 WPF 依赖的 `Core/Workspace/`，通过可注入 `IWorkspaceHost` 支持毫秒级无窗口自动化回归；`EraWindow` 局部文件仅保留视图投影与交互绑定，并通过统一协调器收敛窗体关闭与异步异常边界。
- **基础设施边界、外部脚本协议与外部变更感知（[GameProcessLocator.cs](Core/GameProcessLocator.cs) / [FileAccessBoundary.cs](Core/FileAccessBoundary.cs) / [UserDataStore.cs](Core/UserDataStore.cs) / [ExternalToolProtocol.cs](Core/ExternalToolProtocol.cs) / [ConfigChangeMonitor.cs](Core/ConfigChangeMonitor.cs)）**：进程发现统一走单真源 `GameProcessLocator`（含无句柄内核查询），文件读取显式区分共享观测（`OpenReadShared`）与防 TOCTOU 定钉（`OpenPinnedForCommit`），用户偏好/崩溃日志统一归口 `%LocalAppData%\SnowRunner\SRConfig\`（备用 `%TEMP%`）并严格校验 `NoLinkWithin`；内嵌安装/日志收集脚本全链路通过 UTF-8 `stdin` 管道注入执行（零临时 `.ps1` 落盘），使用带单次随机 `nonce` 的版本化 JSON 回执帧（`SR_RESULT_V1`）与 `Local\SR_ToolCancel_*` 协作式取消事件；`ConfigChangeMonitor` 监听接入目录/副本的 INI 变更，无未保存草稿时自动刷新，有草稿时非阻断提示并支持无冲突合并。
- **外部原样导出与管理进程隔离**：停用、记录损坏、冲突或未完事务时，外部原样导出无需建锁，仅从唯一可核实标准配置目录复制可读单链接文件并复核字节（不授权保存/恢复）。内部备份仍须可写布局与事务校验。管理命令独立于 WPF 窗口入口，以进程映像路径核对同目录存活终端，调用方须同时检查退出码与回报。

---

## 布局版本

[Layout.cs](Core/Installation/Layout.cs) 从 `Bin`、`plugins`、`scripts`、`mods` 定位唯一 `SR_Plugin`（内含 `Config`、`Logs`、`Runtime`、`Diagnostics`、`Backups`、`Feedback`）。首发标准布局**不再支持旧散装目录迁移、整理或原位升级**，旧开发残留原样保留。托管安装另在 `Bin` 根部保留 `SR_Hosted.v2`。

- **`Runtime` 双记录副本**：`layout.json` 与 `installed.json` 为同一记录的两份副本；只缺一份时由一键修复补齐，两份均缺时可按实际引擎只读定位但不追认原有程序，内容矛盾或损坏时保留双方并暂停变更。
- **扩展第三方宿主目录（[HostPaths.cs](Core/Installation/HostPaths.cs)）**：同时识别 `modloader`、`OptiScaler\plugins`、`update` 及 `plugins`/`scripts`/`update` 的普通直接子目录内唯一的正式名 `SR_Engine.asi`/`SR_Engine.dll`。新增位置首次无数据时指向 `Bin\SR_Plugin`，移动后沿用四处标准位置中唯一的原目录。识别范围不授予自动安装或替换权限。
- **路径长度与多份冲突**：首装与试加载在建目录前校验 Windows 路径与暂存名长度；前端备份与撤回使用原生句柄与完整扩展路径。自编译或改名的 x64 DLL/ASI 若带 `.srcfg` 段均列为冲突候选。

<a id="host-maintenance"></a>
#### 第三方宿主与程序维护

| 引擎位置 | 运行条件 | SRConfig 识别 | 自动安装 | 程序维护 |
|---|---|---|---|---|
| `Bin`、`plugins`、`scripts`、`mods` 及各自 `SR_Plugin` | 宿主实际加载且通过布局检查，自有代理另查相邻关系 | 定位唯一标准数据目录 | 沿用原有入口与试加载选位（`Bin` 及其 `SR_Plugin` 仅装 ASI） | 按目标、身份、记录与授权逐项复核 |
| `modloader`、`OptiScaler\plugins`、`update` 及 `plugins`/`scripts`/`update` 普通直接子目录 | 仅外部宿主实际加载（宿主待实测） | 同上，个人配置与 `[666]` 按当前目录核对 | 仅手放，不试装、不叠代理 | 手动更新、停用、恢复与移除引擎 |

手放更新或停用前退出游戏，先把原件移到游戏外个人备份目录，仅放一份正式名引擎并保留个人 `SR_Plugin` 与第三方宿主。遇停用标志或中断事务时先移出额外副本再重新预演，切勿手删标志。

<a id="preview-boundary"></a>
**预演边界**　配置导入、备份恢复、程序变更、停用、恢复与卸载在提交时均重新核对占用与文件身份，不可用预演成功推断必能写入；只读操作不建备份目录、不取写锁；试加载需放探针仍须退出游戏。已有标准开发安装从仓库执行 `.\tools\deploy.ps1 -AppendMissingIni`（支持 `-Target Frontend|Engine`）。

---

## 离线首装

完整解压可信发行包到游戏目录外，关闭游戏后由 `SRConfig.exe` 设置终端「安装插件」或命令行 `--manage "<Bin>" Install` 执行（仓内 [安装脚本](../../安装升级_Install.bat) 作为内嵌源随 `SRConfig.exe` 编译，不再散放于发行包），核对预演清单后确认。

- **加载入口选择与备选载荷**：
  - 默认「自动选择」优先复用试加载确认的已有宿主；无宿主且无冲突时首选自有 **`version.dll`**（取自包内 `proxies/version.dll`）。
  - 备选入口可选自有 `dinput8.dll`（与 `version.dll` 同源）、`hid.dll` 或 `iphlpapi.dll`（统一位于包内 `proxies/` 目录，独立校验与缓存，不同载荷不可互换）。
  - 构建中间名 `build/winmm.dll` 在发行包内统一重命名为 `proxies/version.dll`，**禁止用于 `winmm.dll` 同名新装、自动认领、更新或补回**。已有第三方宿主时可手动选自有入口预演共存，禁止覆盖或叠装第二个本套代理。
  - `Bin` 下 `powrprof.dll`（含 `powrprof.ini`）与 `dinput8.dll.spotter-backup` 均列为可能入口并保留原件；`powrprof.dll` 暂不作为首装宿主。
- **试加载（[EraInstall.cs](App/Settings/EraInstall.cs) / [LoadTrial.cs](Core/LoadTrial.cs)）**：
  - 仅在存在可疑宿主时于 `Bin`/`plugins`/`scripts`/`mods` 及各自 `SR_Plugin` 放空白探针（不装钩子、不写回执），手动进主菜单核验映射后完全退出游戏（不进存档）。
  - 多处命中优先可整套加载的 `SR_Plugin`，同级序 `plugins` > `scripts` > `mods` > 根目录（仅 `mods` 用 DLL；保留旧回执索引映射以免中断清理指错文件）。
  - 手动托管脚本参数：整套用 `-Entry NestedAsi|NestedDll -HostFolder <目录>`，仅外层命中用 `HostedAsi|HostedDll`，根目录用 `NestedRoot|HostedRoot`（手动指定不试加载，托管均留 `Bin\SR_Hosted.v2`）。
- **无人值守与失败回滚**：自动化先 `-DryRun`，再用同选项加 `-NonInteractive -ExpectedPlan <SNAPSHOT>` 执行；失败按文件身份（卷号+文件编号）反向撤回，遇变动停止并保留 `.sr-new-*` 供核对。

---

<a id="program-update"></a>
## 程序更新、停用与卸载

**更新来源**：不做在线更新。「下载插件」仅用浏览器打开 GitHub Releases；「更新插件」只用本地已解压可信发行包，「自动」仅指本地查找。

设置页发现专属目录后进入[程序预演](Core/Installation/ProgramUpdate.cs)；命令行统一使用 `SRConfig.exe --manage "<Bin>" <动作>`（含 `Install`、`RecoverInstall`、`Status`、`Update`、`UpdateModified`、`RepairPrograms`、`RecoverUpdate`、`Withdraw`、`Restore`、`PreviewUninstall`、`Uninstall`、`UninstallEntry`、`RecoverUninstall`）：

| 动作 | 范围与保护 |
|---|---|
| `Update` | 按摘要新增/替换已确认归属的引擎、终端与自有专用入口（同内容跳过；终端自换时由包内终端在原进程退出后复核快照） |
| `UpdateModified` | 仅对仍能核实登记身份、文件 ID 与用途的玩家改版在明确确认备份后替换；选保留则允许其余兼容组件更新 |
| `RepairPrograms` | [一键修复](Core/Installation/Rebuild.cs)补回缺失程序、记录与配置：程序按“登记摘要缓存 → 同摘要外部包 → 同摘要内嵌 → 手选完整包 → 发行终端自带”选源；配置缺失优先从 `saved.json` 找保存前原件，无合格备份才提示新建默认（零字节/坏配置原样保留） |
| `RecoverUpdate` | 退出游戏与目录内终端，在原用户与原目录下按受保护撤销指令（[ProgramTransaction.cs](Core/Installation/ProgramTransaction.cs)）逆序还原；保留 `Runtime\update.pending` 与 `Backups\update-*` |

- **身份与跨版本核对**：[PluginInventory.cs](Core/PluginInventory.cs) 结合 `standalone_hashes` 与 [install_binaries.json](catalog/install_binaries.json) 识别改名副本与历史黑名单；更新自有入口须同时核对记录、文件 ID 与转发角色（不可仅凭相同字节认领第三方代理）；快照按路径、摘要、目标身份与操作范围校验，不把显示标签写入快照。

<a id="v2-withdraw"></a>
### 独立目录停用与恢复

设置页「停用/恢复引擎」（[Withdrawal.cs](Core/Installation/Withdrawal.cs)）将唯一已识别引擎移至 `Runtime\SR_Engine.disabled` 并记原相对路径至 `Runtime\withdraw-<摘要>.txt`，保留所有加载器、托管标记与个人数据（无管理记录亦可操作）。恢复前核对原位与占用，并显示游戏适配提示。命令行预演与管理示例：

```powershell
.\SRConfig.exe --manage "E:\游戏\SnowRunner\Sources\Bin" Install -DryRun
.\SRConfig.exe --manage "E:\游戏\SnowRunner\Sources\Bin" Withdraw | Out-Host
.\SRConfig.exe --manage "E:\游戏\SnowRunner\Sources\Bin" Restore | Out-Host
.\SRConfig.exe --manage "E:\游戏\SnowRunner\Sources\Bin" Uninstall | Out-Host
```

<a id="uninstall-preview"></a>
### 卸载、恢复卸载与重装

退出游戏后在设置页点「卸载/恢复」，查看[预演清单](Core/UninstallPreview.cs)（`WOULD-MOVE` / `SKIP` / `KEEP`）并确认，[Removal.cs](Core/Removal.cs) 将确认归属的原件移至 `Bin` 同级 `.SR-Recovery-<编号>`，默认保留 `Config`、`Logs`、`Backups`、诊断、反馈、救援资料、外部宿主与入口（确认入口独占时脚本另支持 `-LayoutAction UninstallEntry`）。

- 卸载中断保留 `Runtime\removal.pending`，完成后留 `Runtime\removed.json`；重装前均可按同一按钮或 `RecoverUninstall` 逆序恢复原件，无需原包。
- 直接从新包重装提交后结束原卸载恢复入口，旧隔离区原样保留；切勿手删标志文件。

---

## ERA 配置终端、设置终端与运行监测

正式入口 [Entry.cs](App/Entry.cs) 仅保留 ERA 窗口（旧 `--cards` 窗口参数已移除；副本编辑请从设置终端打开）。[EraWindow.xaml.cs](App/EraWindow.xaml.cs) 编排[命令](App/Commands.cs)、[主页](App/Home.cs)、[配置](App/Config/EraConfig.cs)、[差异](App/Config/Changes.cs)、[紧急覆盖](App/Config/Override.cs)、[记录设置](App/Recorder/RecorderSettings.cs)、[主题](App/Visuals/Theme.cs)、[设置](App/Settings/EraSettings.cs)与[运行监测](App/Monitor/EraMonitor.cs)；所有确认弹窗已统一为[纯字符弹窗](App/EraDialog.cs)（默认聚焦取消，支持 `1`/`0`/`Esc`）。

### 配置编辑、草稿与保存事务

- **双版视图与导航**：简洁版（纯黑 + 暖金）与详细版（东京晴夜 6 色，支持「紧凑/展开」双密度与模块前缀折叠导航）在设置终端顶部切换并共用草稿与撤销历史；偏好经 [UserDataStore.cs](Core/UserDataStore.cs) 原子写入 `%LOCALAPPDATA%\SnowRunner\SRConfig\`（`view.txt`、`groups.txt`、`effects.json`、`bulk_paused.json`、`window-placement.json`，只读回退 `%TEMP%` 并兼容读取旧 `%LOCALAPPDATA%\SRConfig\`）。支持 `XButton1`/`XButton2` 或 `Alt+左右` 浏览历史（100 步）、`Ctrl+F` 跨页搜索与指令行（如 `01`、`01 3`、`diff`、`undo`、`reset`）；大列表采用首屏优先 + 视口/空闲分批补齐；`[110]` [演出设置](App/Visuals/EraEffects.cs)支持全开/克制/关/自定义四档。
- **共享草稿与规则推算（[IniSnapshot.cs](Core/IniSnapshot.cs) / [Draft.cs](Core/Draft.cs) / [Rules.cs](Core/Rules.cs)）**：按原字节保留换行、BOM、注释与未知键（UTF-8，4 MiB 上限）；区分启动/热读解析，重复键/坏值/旧别名影响/未知引擎保持只读；`catalog/{pages,choices,rules}.txt` 驱动分组、档位与生效条件提示，缺键需在详细版显式「补入默认值」。
- **保存、差异与回退（[SavePlan.cs](Core/SavePlan.cs) / [SaveStore.cs](Core/SaveStore.cs)）**：`[900]` 核对差异、`[901]` 撤销、`[902]` 放弃、`[903]` 确认保存、`[904]` 恢复默认（保留只读/未知键与 `[666]` 状态）。保存前先在登记 `Backups` 备份受影响原件（自动队列保留最近 5 组）并导出相对内嵌默认 INI 的「仅改动-批次」摘要；替换使用锁定校验 + `.scene` 瞬时原件 + 仅对共享/锁冲突（32/33）25/50/100 ms 退避重试，中断遇 `pending.json` 时重开预览回退。
- **副本模式（[ConfigCopy.cs](Core/ConfigCopy.cs)）**：仅显式打开副本时允许副本路径与登记路径分离，绑定本地文件身份与凭据指纹；配置保存、导入/导出/备份/恢复、环境诊断、前端预览、监测视图与 `[666]` 救援演练均可继续使用且严格隔离在副本目录内，仅安装/修复/卸载/停用及实时抓拍需切回真实游戏目录。

## 设置终端

右上角与配置终端互切（`Esc` 返回并保留草稿）。进入时[Discovery.cs](Core/Discovery.cs) 扫描自身位置、Steam 注册表与库清单（唯一匹配自动选中，多份须手选 `Sources\Bin`）。外观对齐四态优先级 `未识别 > 紧急覆盖 > 详细版 > 简洁版`（含[装饰切片](App/Visuals/EraSettingsDecor.cs)、底栏「预览前端」与「操作说明」）。

- **导入、导出与备份（[IniTransfer.cs](Core/IniTransfer.cs)）**：仅处理 `240Hz.ini`/`SR_Tweaks.ini`/`SR_Coop.ini`；导出与备份均支持「全部/单个」，导入支持「文件/目录」并先预览可写值与跳过项；确认写入前走保存事务备份原件，未知引擎禁写。
- **恢复备份**：合并列出手动备份与已完成自动备份（按时间倒序），支持整组或单文件预览恢复；新版备份校验 `backup.json` 与引擎版本/哈希，整份替换含注释；旧无清单备份仅合并兼容值。
- **环境诊断与问题引导**：[EnvironmentDiagnosis.cs](Core/EnvironmentDiagnosis.cs) 核对进程、启动时间、路径、构建、模块响应与 `winmm`/`version`/`dinput8`/`hid`/`iphlpapi`/`dbghelp` 同名模块快照。选择「导出诊断记录」后指定文件夹，按导出时间生成 UTF-8 TXT，保存本次自动检查摘要与详情。分享前请检查本机路径。「遇到问题」支持填四项描述或逐轮对照（最近 20 轮）并将环境/恢复/玩家记录存 `Diagnostics` 后打包至 `Feedback`。
- **写入互斥**：保存、安装、切换与移除共用登记 `Backups` 下互斥锁；覆盖态拦截卸载、导入与恢复备份，允许预演兼容程序更新。

<a id="monitor"></a>
## [27] 运行监测

顶栏入口或输入 `27` 进入独立监测页（`Esc` 返回）。采用自绘二维 [MAGI 三核决裁仪](App/Monitor/MagiMonitorVisual.cs)（[几何](App/Monitor/MagiGeometry.cs) / [粒子](App/Monitor/MagiParticles.cs)，离页停渲染）、左栏「日志占用与异常现场」纯字符弹层 `EvidenceOverlay` 与右栏[运行记录](App/Monitor/MonitorHistory.cs)（最近 60 条，同观测去重，上滚暂停跟随）。

- **后台观测（[GameMonitor.cs](Core/GameMonitor.cs) / [Observation.cs](App/Monitor/Observation.cs)）**：每 2 秒轮询选定目录游戏进程（最小化有效）；窗口无响应满 30 秒结合 CPU 与近期心跳区分为可能加载/疑似卡死，满 2 分钟提示疑似卡死；插件约每分钟心跳，超 95 秒提示待确认。
- **退出报告与自动异常现场**：退游写入 `Diagnostics\exit` 报告；异常退出自动打包 `incident` 压缩包（退出摘要 + 同局日志与抓拍，默认 `IncidentDays=0` 永久保留，可设 `1–3650` 天在确认新局就绪后按身份释放到期包），可导出至 `Feedback`，不自动上传。
- **[109] 黑匣子与日志总控（[EraDiagnostics.cs](App/Recorder/EraDiagnostics.cs)）**：集中管理各模块事件日志、联机诊断范围、历史局数（`0–64`，默认 `6`，不含上一局）、物理自动抓拍（`0–10` 次，默认 `10`）、手动抓拍（`0–32` 次，默认 `32`）、同类冷却（`6–3600 s`，默认 `30 s`）、联机自动导出与汇总间隔（改后重启生效；支持命令 `28`、`29 1|2|3`、`30`–`38`）。

<a id="file-limits"></a>
### [109] 每局文件容量

每份常规日志可独立设 `1–16 MiB` 整数上限（保存于 `240Hz.ini`，重启生效，即使物理模块关闭亦作用于统一引擎）。默认 `boot.log`/`240hz.log`/`coop.log`/`plugin_conflicts.jsonl` 各 `2 MiB`、`tweaks.log` `3 MiB`、`trace.log` 与四份越野 CSV 各 `1 MiB`。单文件触限仅停写该文件，调大容量不开启已关闭采样；崩溃报告、物理与联机抓拍独立保留。

<a id="history-limit"></a>
### [109] 历史容量

在黑匣子与日志设置或输入 `28 <MiB>` 设置 `HistoryLimitMiB`（`16–4096 MiB`，默认 `256 MiB`，重启生效，救援期用默认）。计入 `Logs/history`、`Logs/prev` 与 `Diagnostics`（不含当前局与 `Feedback`），只轮转已登记历史局，不清理上一局、诊断报告、保全现场与反馈包。

---

## [666] 三页救援操作

配置、设置与运行监测共用[状态行与任务控制](App/Rescue/Interaction.cs)与[救援页](App/Rescue/Standard.cs)（[后台核对](App/Rescue/Opening.cs)）。

- **交互与边界**：打开、仅检查、取消不改标记；存在未保存草稿、游戏运行中或处于独立副本时，以非阻断提示说明作用范围与生效时机并允许继续查看与切换（保留内存草稿、不改写个人 INI），仅保留并发锁、记录冲突与中断续办硬底线；确认切换后，目录「已改」统计会标注策略强制关闭的开关（[Override.cs](App/Config/Override.cs)，不写入草稿），被覆盖模块与配置锁定只读（保留浏览、搜索、`[26]` 抓拍、`[900]` 查差异与 `[666]` 解除）。确认解除须明确告知返回保留救援、确认后下次启动恢复个人配置。
- **保存现场与临时增强（[Evidence.cs](Core/Rescue/Evidence.cs) / [SceneSources.cs](Core/Rescue/SceneSources.cs)）**：点「保存现场并开始救援」先按进程创建时间、构建与引擎路径锁定当局并尝试抓拍；原件存于 `Backups` 按内容去重复用（每轮最多 `256 MiB`、单日志最多前 `16 MiB`，活动期受保护），三份 INI 不齐或变动不可切换。标准首轮可单勾增强记录（联机诊断升至 3 级，1 小时内首次启动消费，仅该局有效）。
- **体检与正常基准（[Baseline.cs](Core/Rescue/Baseline.cs) / [Modes.cs](Core/Rescue/Modes.cs)）**：仅检查按四组给建议并对照默认/救援前/最近正常原件；核对局次体验后可点「这次玩起来正常」登记正常基准（副本、草稿未处理、异常或覆盖中不登记正常基准）。进入救援后，可在左栏「保守功能配置」或 `[666]` 直接随时开关保守模式（运行中切换于下次启动生效，副本中仅作用于当前副本），或在 `[666]` 切换正常配置试用；永久采用正常配置须解除救援后由恢复备份操作。

### 救援记录与中断恢复

[Journal.cs](Core/Rescue/Journal.cs) 与 [DefaultOverride.cs](Core/DefaultOverride.cs) 沿用 `Backups` 互斥锁，按事务阶段、文件身份（卷号+文件编号）与内容独立核对标记与暂存原件（前端重查布局身份时仅排除面向玩家的救援提示文字，保留安装记录/路径/协议校验）。切换中断重开 `[666]` 核对并明确继续；同路径换入同内容新文件或登记不匹配时保留双方并转只读提示。

<a id="rescue-update"></a>
### 救援中更新程序

「安装插件」先根据所选游戏目录区分首装与更新。覆盖锁定期间，首装在查找或选择发行包前就会被拦截，配置导入也会被拦截。已有安装仍可检查兼容更新。

救援记录按本地现场编号、轮次与前一事件摘要核对，单换前端重写安装记录不判为救援中断。退游后选本地包预演会列出当前救援安排：不支持本轮策略时暂停引擎替换（可仅更新兼容前端，或先结束救援）；救援期修复不写个人 INI；标准/保守不要求 `TrialSchema` 一致，正常试用要求快照、终端与引擎字段兼容。

<a id="rescue-feedback"></a>
### 逐轮回访和本地反馈

[FollowUp.cs](Core/Rescue/FollowUp.cs) 沿用 Round 对比，将 `visit` 按救援编号、修订号与摘要追加至 `Diagnostics`（更正保留旧答案，支持无回执未绑定填写）。[收集器](../../收集日志_CollectLogs.bat)与前端共用救援分支（`-GameBin`、`-RescueId`、`-WithNotes`、`-WithEvidence` 单项 `16 MiB`/合计 `64 MiB`、`-NonInteractive` + `-ExpectedRescue`）。支持人员先读 `SUMMARY.txt`，再按 `rescue.json` 的 `events`/`visits`/`files` 核对（不可从最近 20 条通用记录推断第一轮缺失）。
- 临时关闭入口直接收敛至 `[000]` 主界面三模块开关与左栏「配置终端」`[100..107]` 大类开关：平常模式主界面三模块开关仍控制模块总开关 `Enabled`（停用/启用模块），左栏大类开关走一步可撤销草稿（仅关闭开启项并记录挂起快照、不误改原本默认关闭或个人关闭项，全关态再点按快照恢复原配置并随 `[903]` 保存按目录持久化，折叠子项可单开、中栏支持 `3B` 跨页多选与批量开关）；救援模式下左上角展示三条状态指导（当前生效 / 生效方式 / 下一步），主界面三模块开关仅控制模块内全部功能（不停用模块），左栏大类开关写入 `SR666V4` 掩码（折叠子项开关禁用）并由 `SR_Engine` 实时热重载生效（部分启动期功能需重启生效），主/子两级「改动」标识与子功能对齐，旧引擎仍兼容无掩码的 `SR666V3` 救援记录。
