# `SRConfig` 构建、专项测试与维护反例清单

> 架构与功能契约见 [README.md](README.md)。
> 以下所有命令均从 `插件工程/` 根目录执行；工程已拆分为 `App/SRConfig.csproj`、`Deploy/SRDeploy.csproj`、`RoundTrip/SRConfig.RoundTrip.csproj` 与 `Tests/SRConfig.Tests.csproj`（见 `SRConfig.slnx`），彻底避免并行 WPF 构建 `MSB1050`；正式 `SRConfig.exe` 不含任何测试代码或 NuGet 测试包。

---

## 1. 本地构建、产物复用与单文件发布

```powershell
# 统一并行构建 4 个工程（首次需联网 restore MSTest 到本机 NuGet 缓存，之后可全程 --no-restore 离线）
dotnet build tools/config_ui/SRConfig.slnx --no-restore -m

# 显式构建正式前端（零测试依赖）
dotnet build tools/config_ui/App/SRConfig.csproj --no-restore

# 显式构建测试工程（MSTest + Microsoft.Testing.Platform，输出 SRConfig.Tests.dll/.exe）
dotnet build tools/config_ui/Tests/SRConfig.Tests.csproj --no-restore

# 验证真实嵌入资源（需先有引擎产物）
dotnet build tools/config_ui/Tests/SRConfig.Tests.csproj --no-restore -p:SRRelease=true -o build/entry-tests

# 单文件发布（默认框架依赖，依赖系统 .NET 9 Desktop Runtime x64，约 1.7 MB）
dotnet publish tools/config_ui/App/SRConfig.csproj -c Release -r win-x64 --self-contained false -p:PublishSingleFile=true -o build/ui-preview
# 如需无 .NET 环境的独立单文件包（约 130 MB / ZIP 约 58 MB），改用 --self-contained true：
dotnet publish tools/config_ui/App/SRConfig.csproj -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -o build/ui-standalone
```

> 所有脚本必须显式传 `.csproj` 路径（禁止传目录 `tools/config_ui/App`），日常测试通过 `tools/verify_engine.py ensure-dotnet <profile>` 复用 `build/dotnet/<profile>/` 缓存产物。修改 `App/` / `Core/` / `Tests/` 后运行 `.\tools\sr.ps1 ui-test` 同步检查编译清单、页面资源一致与正式入口拒绝测试参数（错误参数返回码 `2`）。

---

## 2. 推荐统一入口与 `pytest` / MSTest (MTP) 覆盖边界

```powershell
# 查看 Editor 与完整 ERA 的精确覆盖边界（JSON）
.\tools\sr.ps1 ui-test -ListCoverage

# 默认前端回归（规则、C 解析对照、契约、能力报告 + Core/Editor，共享编译缓存）
.\tools\sr.ps1 ui-test

# 完整前端回归（追加完整 ERA 布局/交互/诊断/救援 + 入口选项 + 三层防弹窗/超时护栏）
.\tools\sr.ps1 ui-test -FullEra

# 追加单文件中文路径解包与跨版本读写往返（修改 Schema 或 Core 共享模型后必跑）
.\tools\sr.ps1 ui-test -FullEra -Roundtrip

# 直接运行 MSTest (MTP) 分类筛选与 TRX 报告
.\build\dotnet\tests-debug\SRConfig.Tests.exe --list-tests
.\build\dotnet\tests-debug\SRConfig.Tests.exe --results-directory build\.verify\trx --report-trx --timeout 180s --filter "TestCategory=Era|TestCategory=Guard"

# 直接运行 pytest 单项或并发安装回归
python -X utf8 -m pytest tools/test_config_contract.py tools/test_config_ui.py tools/test_config_builds.py
python -X utf8 -m pytest tools/tests/test_verify_engine.py -v
```

**三层防意外弹窗与超时卡死护栏**（[SystemDialogService.cs](App/SystemDialogService.cs) + [UnattendedGuard.cs](Tests/UnattendedGuard.cs)）：
1. **架构拦截**：全应用原生弹窗统一经 `ISystemDialogService`，自动化测试默认挂载 `FailFastDialogService`，未 Mock 的弹窗毫秒级抛异常并落盘截图与 `dialog_blocked.json`。
2. **Win32 `WH_CBT` 钩子兜底**：自动捕获并关闭 STA 线程上意外弹出的 `#32770` 原生模态对话框，记录 `cbt_intercept.json`（含用例名、最后步骤与证据目录）。
3. **限时看门狗与进程树清理**：超期自动 `Dispatcher.ExitAllFrames()` 并落盘 `timeout_report.json`；外层执行器超时自动清理子进程树，绝不无限等待。

---

## 3. `SRConfig.Tests.dll` 专项命令索引

编译 `dotnet build tools/config_ui/App -p:SRConfigTests=true` 后运行（下列专项与 GUI 交互测试建议按需分项执行；涉及安装环境的专项等当前开发收口后集中运行）：

| 专项参数 | 对应源码 | 覆盖范围 |
|---|---|---|
| `--contract-test build/SR_Engine.asi` | [EngineContract.cs](Core/EngineContract.cs) | 只读校验真实 `.srcfg` 声明与内嵌默认 INI |
| `--program-test` | [ProgramTests.cs](Tests/ProgramTests.cs) | 程序更新、一键修复、中断恢复与资源校验（加 `-p:SRRelease=true` 验真实嵌入） |
| `--settings-test build/terminal` | [Settings.cs](Tests/Settings.cs) | 设置终端预演、安装、代理保护、打包、重复模块与确认后变更（运行前退出游戏） |
| `--era-test "build/era-$([guid]::NewGuid()).png"` | [Era.cs](Tests/Era.cs) / [EraSimple.cs](Tests/EraSimple.cs) / [EraDetailsTest.cs](Tests/EraDetailsTest.cs) | 简洁版/详细版布局、分批渲染计时 `_load.txt`、快捷改档、筛选、折叠与撤销 |
| `--editor-test` | [EraEditorTests.cs](Tests/EraEditorTests.cs) / [EraCopyTest.cs](Tests/EraCopyTest.cs) | 共享草稿、快捷编号、切版撤销、副本隔离与保存预览（与 `--era-test` 分跑防键盘焦点冲突） |
| `--entry-test build/entry` | [Era.cs](Tests/Era.cs) | 入口单选折叠面板展开/收起切换，防 WPF 同名 RadioButton 双选 |
| `--trial-test build/trial-tests [<测试包.zip>]` | [LoadTrialTests.cs](Tests/LoadTrialTests.cs) | 试加载异常退出、多命中、换件阻断、单份部署与 Steam `.` 路径规整 |
| `--loader-test <本机可信测试包.zip>` | [LoaderChainTests.cs](Tests/LoaderChainTests.cs) | 实际宿主连续回归（需 `build/ual974-test.bin` 与参考目录，先退出游戏，结果留 `build/chain-*`） |
| `--module-sources` | [EnvironmentDiagnosis.cs](Core/EnvironmentDiagnosis.cs) | 同名模块来源快照测试 |
| `--standby` | [EraWindow.xaml.cs](App/EraWindow.xaml.cs) | 直接预览「未识别 · 待启动」冷灰锁定态 |
| `--capabilities "<登记目录>" "<输出.json>"` | [Compatibility.cs](Core/Compatibility.cs) | 正式构建只读清点键名与重复次数（`0` 成功、`1` 路径/写错、`2` 文件名不合规） |

相关测试切片还包括：[Saving.cs](Tests/Saving.cs)（`ReplaceFileW` 共享冲突与 `.scene` 回退）、[LocalWritesTests.cs](Tests/LocalWritesTests.cs)（临时脚本短写/满盘注入）、[PluginInventoryTests.cs](Tests/PluginInventoryTests.cs)（身份与黑名单回归）、[ConfigLayoutTests.cs](Tests/ConfigLayoutTests.cs)（布局隔离）、[EraMonitorTest.cs](Tests/EraMonitorTest.cs)（监测页）、[EraLiveTest.cs](Tests/EraLiveTest.cs) / [SceneTests.cs](Tests/SceneTests.cs) / [RescueTests.cs](Tests/RescueTests.cs) / [RescueUpdateTests.cs](Tests/RescueUpdateTests.cs) / [RescueInteraction.cs](Tests/RescueInteraction.cs)（`[666]` 救援全链路）。

---

## 4. 高频维护反例速查（防回退）

1. **条件编译内嵌 C 源码陷阱**：C# 条件编译排除块仍识别行首 `#include`/`#ifdef` 预处理指令，故测试宿主独立存放于 [Tests/loader_chain_host.c](Tests/loader_chain_host.c)，修改时须同时验证 Debug 与 Release 编译。
2. **临时目录双堵测试**：仅测目标目录权限会漏掉批处理临时脚本与 PowerShell 编译 C# 临时文件；预演/查询经内存与标准输入传参，避免依赖临时目录写盘（见 `pack_release.py` 自检与 `test_install_paths.ps1`）。
3. **跨面板单选与折叠记忆**：折叠面板未入可视树时同名 WPF 单选组可能双选，跨面板切换须主动清除前项；验证折叠记忆须从筛选态切版再回看，防筛选结果污染 `groups.txt`。
4. **登记布局夹具**：读写/能力回归须由 [ConfigFixture.cs](Tests/ConfigFixture.cs) 建立标准登记布局，平铺 INI 与引擎会在解析前被布局校验直接拒绝。
5. **进程退出码与同 PID 复用**：外部启动游戏退出后 `Process.ExitCode` 可能不可读，须在运行期持有限查询句柄；保全与诊断须按进程创建时间、构建号与引擎路径锁定同局，不可凭 PID 或修改时间推定。
6. **最小窗按钮命中与嵌套弹窗快捷键**：验收三页按钮须做中心点命中测试（单查 `IsVisible` 会漏屏外裁切）；嵌套弹窗须截断底层数字快捷键；修改救援策略须同步核对 XAML 静态提示与动态预览。
7. **PowerShell 5.1 空输出与有序字典**：PS 5.1 会把无输出分支序列化为空对象（托管记录须显式写空字符串）；回访按轮次与修订号数值排序时须显式读取有序字典键。
8. **三类代理用途核对**：编译优化可能拆散日志文件名，三种代理共享布局代码，用途核对须结合转发接口并验证交叉套用互斥，不可只搜共享字符串。
