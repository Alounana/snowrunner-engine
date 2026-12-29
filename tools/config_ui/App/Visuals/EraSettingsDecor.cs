using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;

public partial class EraWindow
{
    enum SettingsDecorKind
    {
        Welcome,
        InstallDone,
        InstallCancel,
        RemoveDone,
        RemoveCancel,
        CompatClean,
        CompatWarn,
        DownloadPortal,
        ImportPreview,
        ImportSame,
        ImportDone,
        ExportDone,
        BackupDone,
        BackupList,
        BackupEmpty,
        RestoreDone,
        LogsDone,
        LogsPartial,
        SendLogsPortal,
        Busy,
        Error,
        OverrideBlocked,
        HoverInstall,
        HoverRemove,
        HoverDownload,
        HoverCheck,
        HoverImport,
        HoverExport,
        HoverBackup,
        HoverRestore,
        HoverPackLogs,
        HoverSendLogs,
        HoverBin
    }

    static readonly string[] SettingsBusyBars = ["[▓▓░░░]", "[░▓▓░░]", "[░░▓▓░]", "[░░░▓▓]", "[▓░░░▓]"];

    bool settingsDecorLocked;
    bool suppressSettingsHover;
    SettingsDecorKind currentSettingsDecor = SettingsDecorKind.Welcome;
    ConfigLockMode settingsDecorLockMode = ConfigLockMode.None;
    string lastWelcomeThemeKey = "";
    DispatcherTimer? settingsBusyTimer;
    int settingsBusyTick;

    string CurrentSettingsWelcomeKey() => StandbyLocked
        ? (pluginDetected && previewStandby ? "sb-preview" : "sb")
        : OverrideLocked ? "ov"
        : detailed ? "tokyo" : "simple";

    (string Text, string Color) DefaultSettingsFlavor()
    {
        if (StandbyLocked)
            return (pluginDetected && previewStandby
                ? T("当前正预览未识别待启动态 · 点顶部横幅或底栏「恢复正常态」退出 · Esc 返回配置终端")
                : T("未检测到配套插件 · 请先选择游戏目录或安装插件 · Esc 返回配置终端"), "#8A909C");
        if (OverrideLocked)
            return (T("救援模式进行中 · 可更新兼容程序，卸载/导入/恢复已拦截 · 在顶部「666 救援」确认结束"), "#C48A8A");
        return (T("选好右侧模式后点击左侧操作按钮执行 · 按 Esc 返回配置终端"), detailed ? "#8FA0CC" : "#8A8A8A");
    }

    void ShowSettingsDecor(SettingsDecorKind kind, string? customLine = null, bool lockBanner = false, string? pillText = null, string? pillColor = null)
    {
        settingsDecorLocked = lockBanner;
        currentSettingsDecor = kind;
        settingsDecorLockMode = LockMode;
        SettingsDecorContent.Children.Clear();

        switch (kind)
        {
            case SettingsDecorKind.Welcome:
            {
                bool sb = StandbyLocked;
                bool ov = OverrideLocked;
                bool tokyo = detailed && !sb && !ov;
                lastWelcomeThemeKey = CurrentSettingsWelcomeKey();
                if (sb)
                {
                    bool previewing = pluginDetected && previewStandby;
                    BuildArtBox(T("╔═ ○ SNOWRUNNER 设置终端 · 未识别待命 "), "═", "╗", "║ ", " ║", "╚", "╝",
                        "#4A4E56", "#D0D4DC", "#121418",
                        "   ___     \n _|___|_   \n[__SR___]= \n  O   O    ", "#7E8490",
                        previewing ? T("(´・ω・`) 当前为未识别待启动态预览，左侧操作仍按实机目录可用")
                            : T("(´・ω・`) 未检测到配套插件，请先定位游戏目录或安装插件"), "#D4D8E0",
                        previewing ? T("░▒▓ 点顶部横幅或底栏「恢复正常态」即可退出预览 ▓▒░")
                            : T("░▒▓ 点上方「选择目录」或左侧「安装插件」· 也可点底栏「预览前端」 ▓▒░"), "#8C929E",
                        "⟦ STANDBY ⟧", "#9CA2AC");
                    SetSettingsPill(pillText ?? (previewing ? T("○ 未识别预览") : T("○ 未识别")), pillColor ?? "#9CA2AC");
                }
                else if (ov)
                {
                    BuildArtBox(T("╔═ ▲ SNOWRUNNER 设置终端 · 覆盖锁定 "), "═", "╗", "║ ", " ║", "╚", "╝",
                        "#8E2C2C", "#FF7878", "#180606",
                        "   ___     \n _|___|_   \n[__SR___]= \n  O   O    ", "#C85050",
                        T("▲ 救援模式进行中：可更新兼容程序，已拦截卸载与配置导入/恢复"), "#F5C4C4",
                        T("░▒▓ 导出配置、备份配置、环境诊断与打包日志仍可使用 · 按 [666] 确认解除 ▓▒░"), "#C48888",
                        "⟦ OVERRIDE ⟧", "#FF6B6B");
                    SetSettingsPill(pillText ?? T("▲ 覆盖锁"), pillColor ?? "#FF6B6B");
                }
                else
                {
                    BuildArtBox(T("╔═ ✦ SNOWRUNNER 设置终端 · 整备台 "), "═", "╗", "║ ", " ║", "╚", "╝",
                        tokyo ? "#3B4C73" : "#585028", tokyo ? "#7DCFFF" : "#FFD700", tokyo ? "#111726" : "#090804",
                        "   ___     \n _|___|_   \n[__SR___]= \n  O   O    ", tokyo ? "#7AA2F7" : "#B89A48",
                        T("(｀・ω・´)ゞ 准备好了，选好左侧操作即可开始"), tokyo ? "#E6EEFF" : "#E0D6B0",
                        T("░▒▓ 引擎安装 · 配置备份与导入 · 本地日志打包 ▓▒░"), tokyo ? "#8FA0CC" : "#8AA88E",
                        "⟦ READY ⟧", tokyo ? "#73E2B8" : "#70C070");
                    SetSettingsPill(pillText ?? T("⟦ 待命 ⟧"), pillColor ?? (tokyo ? "#73E2B8" : CGreen));
                }
                break;
            }

            case SettingsDecorKind.InstallDone:
                BuildArtBox(T("╔═ ★ 感谢安装 · THANK YOU "), "═", "╗", "║ ", " ║", "╚", "╝",
                    "#388450", "#8EF0A4", "#06160C",
                    "  ✦  ✧  \n ░▒▓█▓▒░ \n  ✧  ✦  ", "#70D88A",
                    T("ヽ(✿ﾟ▽ﾟ)ノ 感谢安装！组件已就位，请重启游戏核对加载"), "#C8F8D4",
                    customLine ?? T("祝游玩顺利 · 随时可切回配置终端微调参数"), "#82B892",
                    "◢ INSTALLED ◣", "#7EE096");
                SetSettingsPill(pillText ?? T("◢ 已安装 ◣"), pillColor ?? CGreen);
                break;

            case SettingsDecorKind.InstallCancel:
                BuildSimpleBox(T("┌─ 已取消安装 · CANCELLED "), "─", "┐", "│ ", " │", "└", "┘",
                    "#585858", "#C8C8C8", "#0A0A0A",
                    T("(´・ω・`) 试加载已结束，未安装引擎或新增入口"), "#D0D0D0",
                    customLine ?? T("核对好发行包来源后，随时可以再点「安装插件」。"), "#8A8A8A",
                    "[ PREVIEW ONLY ]", "#8E8E8E");
                SetSettingsPill(pillText ?? T("⟦ 已取消 ⟧"), pillColor ?? "#9A9A9A");
                break;

            case SettingsDecorKind.RemoveDone:
                BuildArtBox(T("╭─ 安详离开 · REST IN BACKUP "), "─", "╮", "│ ", " │", "╰", "╯",
                    "#685878", "#D0B8E8", "#0D0A12",
                    "      )      \n     (_)     \n  ╔═══╗  \n  ╚═══╝  ", "#B8A0D0",
                    T("(っ˘ω˘ς) 插件已安全移出游戏目录，安详离开"), "#DFD2EE",
                    customLine ?? T("个人 INI、存档与日志均已保留，原文件存放在 Backups。"), "#9A8EB0",
                    "◇ BACKED UP ◇", "#B8A0D0");
                SetSettingsPill(pillText ?? T("◇ 已移出 ◇"), pillColor ?? "#C4A8E0");
                break;

            case SettingsDecorKind.RemoveCancel:
                BuildSimpleBox(T("╭─ 已取消删除 · KEPT "), "─", "╮", "│ ", " │", "╰", "╯",
                    "#3E7258", "#8AD8A8", "#07120C",
                    T("(´∀`) 插件继续保留在游戏目录中，未做任何改动"), "#C8EED6",
                    customLine ?? T("如需排查兼容性，可先点「环境诊断」查看清单。"), "#7FA890",
                    "⟦ KEPT ⟧", "#7AC898");
                SetSettingsPill(pillText ?? T("⟦ 已保留 ⟧"), pillColor ?? CGreen);
                break;

            case SettingsDecorKind.CompatClean:
                BuildArtBox(T("╭─ ◇ 兼容性检查 · RADAR CLEAR "), "─", "╮", "│ ", " │", "╰", "╯",
                    "#387878", "#84E0E0", "#061416",
                    "  .─.  \n◄((●))►\n  '─'  ", "#70C8C8",
                    T("( •̀ ω •́ )✧ 检查完成，未发现重复模块或明显冲突"), "#C8F0F0",
                    customLine ?? T("文件层检查通过；实际联机与运行表现仍以游戏实测为准。"), "#7EA8A8",
                    "◢ CLEAR ◣", "#78D8D8");
                SetSettingsPill(pillText ?? T("◢ 文件已查 ◣"), pillColor ?? "#78D8D8");
                break;

            case SettingsDecorKind.CompatWarn:
                BuildArtBox(T("╞═ ▲ 兼容性提醒 · RADAR PING "), "═", "╡", "│ ", " │", "╘", "╛",
                    "#9A6B28", "#FFC468", "#161006",
                    "  .─.  \n◄((!))►\n  '─'  ", "#FFA840",
                    T("(・_・;) 检测到需要核对的文件或运行状态"), "#F0D4A8",
                    customLine ?? T("请对照下方扫描报告逐项核对，确认文件来源和实际加载位置。"), "#B89868",
                    "▲ REVIEW ▲", "#FFA840");
                SetSettingsPill(pillText ?? T("▲ 请核对 ▲"), pillColor ?? COrange);
                break;

            case SettingsDecorKind.DownloadPortal:
                BuildSimpleBox(T("╔═ ↗ 前往下载 · GITHUB RELEASES "), "═", "╗", "║ ", " ║", "╚", "╝",
                    "#3E6498", "#94C2F8", "#070E18",
                    T("» » »  (ﾉ◕ヮ◕)ﾉ*:･ﾟ✧ 已用默认浏览器打开项目 Releases 页面"), "#CCE0FA",
                    customLine ?? T("下载并解压发行包后，回到这里点「安装插件」即可。"), "#84A2C8",
                    "↗ EXTERNAL", "#88B8EE");
                SetSettingsPill(pillText ?? T("↗ 已打开网页"), pillColor ?? CBlue);
                break;

            case SettingsDecorKind.ImportPreview:
                BuildSimpleBox(T("╞═ ▚▚ 导入预览 · INI MERGE ▞▞ "), "┄", "╡", "│ ", " │", "╰", "╯",
                    "#7E6E30", "#FFD700", "#110E05",
                    T("请核对下方待写入的配置差异与跳过项，目前尚未修改游戏文件"), "#E8DCB0",
                    customLine ?? T("确认无误后点击底栏「备份并导入游戏」执行写入。"), "#A89B70",
                    "⟦ PREVIEW ⟧", "#FFD700");
                SetSettingsPill(pillText ?? T("⟦ 待确认 ⟧"), pillColor ?? CGold);
                break;

            case SettingsDecorKind.ImportSame:
                BuildSimpleBox(T("┌─ ◇ 无需改动 · UP TO DATE ◇ "), "─", "┐", "│ ", " │", "└", "┘",
                    "#487858", "#8AD8A0", "#07120A",
                    T("ヽ(✿ﾟ▽ﾟ)ノ 所选内容与游戏现有配置一致，不需要写入"), "#CBEAD4",
                    customLine ?? T("未触碰任何磁盘文件，也没有生成多余备份。"), "#84A890",
                    "⟦ SAME ⟧", "#78C88E");
                SetSettingsPill(pillText ?? T("⟦ 无差异 ⟧"), pillColor ?? CGreen);
                break;

            case SettingsDecorKind.ImportDone:
                BuildSimpleBox(T("┏━▣══ 配置已导入 · IMPORTED ══▣"), "━", "┓", "┃ ", " ┃", "┗", "┛",
                    "#3A8252", "#8EE6A4", "#06150B",
                    T("▪▫■ (•̀ᴗ•́)و 兼容配置已写入游戏，原文件已提前备份 ■▫▪"), "#CEF4D8",
                    customLine ?? T("配置终端已重读，进游戏前请核对设置。"), "#80B490",
                    "◢ APPLIED ◣", "#7CE096");
                SetSettingsPill(pillText ?? T("◢ 已导入 ◣"), pillColor ?? CGreen);
                break;

            case SettingsDecorKind.ExportDone:
                BuildSimpleBox(T("┌─ ❖ 配置已导出 · EXPORTED ❖ "), "─", "┐", "│ ", " │", "└", "┘",
                    "#44749C", "#94C8F4", "#071018",
                    T("(｀・ω・´) 已按原字节复制并校验，副本已存到指定目录"), "#CCE4FA",
                    customLine ?? T("导出目录可留作备份，也可分享后通过「导入配置」合入。"), "#84A8C8",
                    "╡ COPY OK ╞", "#88C0EE");
                SetSettingsPill(pillText ?? T("❖ 已导出 ❖"), pillColor ?? CBlue);
                break;

            case SettingsDecorKind.BackupDone:
                BuildSimpleBox(T("┏━ ▣ 备份已保存 · SNAPSHOT VAULT "), "━", "┓", "┃ ", " ┃", "┗", "┛",
                    "#8A742E", "#F0D470", "#141005",
                    T("[■■■■■■] (￣▽￣)ゞ 已安全存入 Backups\\INI，随时可恢复"), "#F4E4A8",
                    customLine ?? T("附带校验清单 backup.json，支持整组或单份精准恢复。"), "#B8A670",
                    "▣ SEALED", "#E8C860");
                SetSettingsPill(pillText ?? T("▣ 已备份 ▣"), pillColor ?? CGold);
                break;

            case SettingsDecorKind.BackupList:
                BuildSimpleBox(T("╞═ ◄◄ 备份列表 · [◎══◎] · TIME REWIND "), "─", "╡", "│ ", " │", "╰", "╯",
                    "#3C7E82", "#84DCDC", "#061315",
                    T("按本机时间从新到旧排列 · 点「全部」或单个文件名预览恢复"), "#CBEFEF",
                    customLine ?? T("整组备份也可只挑其中一份 INI 单独恢复，其余文件保持原样。"), "#7EA8AA",
                    "◄◄ ARCHIVE", "#7CD0CC");
                SetSettingsPill(pillText ?? T("◄◄ 备份列表"), pillColor ?? "#7CD0CC");
                break;

            case SettingsDecorKind.BackupEmpty:
                BuildSimpleBox(T("┌─ [◎  ◎] 暂无备份 · EMPTY "), "─", "┐", "│ ", " │", "└", "┘",
                    "#585858", "#B8B8B8", "#0A0A0A",
                    T("(´・ω・`) 还没有找到可用备份记录"), "#D0D0D0",
                    customLine ?? T("可以先点左侧「备份配置」为当前游戏 INI 留存一份快照。"), "#888888",
                    "[ 0 ITEMS ]", "#888888");
                SetSettingsPill(pillText ?? T("⟦ 空列表 ⟧"), pillColor ?? "#8E8E8E");
                break;

            case SettingsDecorKind.RestoreDone:
                BuildSimpleBox(T("╔═ ◄◄ 恢复完成 · REWIND DONE ◄◄ "), "═", "╗", "║ ", " ║", "╚", "╝",
                    "#3A8488", "#8CE8E8", "#061517",
                    T("←← (っ˘ω˘ς) 已恢复到所选备份，恢复前的原文件也已备份"), "#CCF4F4",
                    customLine ?? T("配置终端已重读，如需撤销可再选刚生成的自动备份。"), "#7FB4B8",
                    "◄◄ RESTORED", "#7CE0E0");
                SetSettingsPill(pillText ?? T("◄◄ 已恢复"), pillColor ?? "#7CD0CC");
                break;

            case SettingsDecorKind.LogsDone:
                BuildSimpleBox(T("┏━ ░▒▓ 日志已打包 · LOCAL ZIP ▓▒░ "), "━", "┓", "┃ ", " ┃", "┗", "┛",
                    "#68589C", "#C8B8F8", "#0C0916",
                    T("(｀・ω・´)ゞ 压缩包已保存在本地，不会自动上传"), "#E0D6FA",
                    customLine ?? T("发给他人排查前，建议先确认里面是否包含个人目录路径或联机信息。"), "#9A8EC0",
                    "▣ LOCAL ONLY", "#C4B4F0");
                SetSettingsPill(pillText ?? T("░▒▓ 已打包"), pillColor ?? "#C4B4F0");
                break;

            case SettingsDecorKind.LogsPartial:
                BuildSimpleBox(T("┌─ ▲ 部分内容未收集 · PARTIAL ▲ "), "─", "┐", "│ ", " │", "└", "┘",
                    "#9A6B28", "#FFC060", "#161006",
                    T("(・_・;) 压缩包已生成，但有部分文件未能收集"), "#F2D6A8",
                    customLine ?? T("请核对下方警告信息；需要时可切换「手动」重新指定输出位置。"), "#B89868",
                    "▲ PARTIAL", "#FFA840");
                SetSettingsPill(pillText ?? T("▲ 部分缺失"), pillColor ?? COrange);
                break;

            case SettingsDecorKind.SendLogsPortal:
                BuildSimpleBox(T("╭─ (( ◈ )) 反馈页面 · GITHUB ISSUES "), "─", "╮", "│ ", " │", "╰", "╯",
                    "#466898", "#94C4F8", "#070E18",
                    T("·−· −−− ··−  已用默认浏览器打开项目 Issues 页面"), "#CCE2FA",
                    customLine ?? T("本工具不会自动上传文件，请在网页中按需手动附带刚打好的日志 ZIP。"), "#84A4C8",
                    "↗ NO UPLOAD", "#88B8EE");
                SetSettingsPill(pillText ?? T("↗ 反馈页"), pillColor ?? CBlue);
                break;

            case SettingsDecorKind.Busy:
                BuildSimpleBox(T("╞═ ◈ 正在处理 · WORKING "), "─", "╡", "│ ", " │", "╰", "╯",
                    "#467888", "#88D8E8", "#071115",
                    customLine ?? T("正在执行，请稍候（期间请勿启动游戏）…"), "#D0EEF4",
                    T("完成后会自动刷新状态与详细结果。"), "#7FA4B0",
                    "⟦ BUSY ⟧", "#78CECE");
                SetSettingsPill(pillText ?? T("⟦ 处理中 ⟧"), pillColor ?? "#78CECE");
                break;

            case SettingsDecorKind.Error:
                BuildSimpleBox(T("╔═ ⚠ 操作未完成 · NOTICE ⚠ "), "═", "╗", "║ ", " ║", "╚", "╝",
                    "#9C3838", "#F48484", "#180808",
                    T("(´・ω・`) 执行未能完成，请查看下方具体提示"), "#F6C8C8",
                    customLine ?? T("自动模式失败时，可切到右侧「手动」再点击左侧操作按钮重试。"), "#BE8484",
                    "⚠ HALTED", "#F07878");
                SetSettingsPill(pillText ?? T("⚠ 未完成"), pillColor ?? CRed);
                break;

            case SettingsDecorKind.OverrideBlocked:
                BuildSimpleBox(T("╔═ ▲ [666] 救援设置只读 ▲ "), "═", "╗", "║ ", " ║", "╚", "╝",
                    "#A83434", "#FF7878", "#1A0606",
                    T("当前处于紧急覆盖锁定态，已拦截对游戏配置的导入与恢复"), "#F6C4C4",
                    customLine ?? T("请在 [666] 确认结束救援后再操作。"), "#C48484",
                    "▣ LOCKED", "#FF6868");
                SetSettingsPill(pillText ?? T("▣ 已拦截"), pillColor ?? CRed);
                break;

            case SettingsDecorKind.HoverInstall:
                BuildCompactPreview(T("✦ 安装插件 · DEPLOY"), "#3A8252", "#88DC98", "#06120A",
                    T("░▒▓ 首装入口 · 自动选择 / HID / IPHLPAPI / 高级选项 ▓▒░"),
                    T("支持「自动」查找工具旁发行包，或「手动」指定解压目录。"));
                break;

            case SettingsDecorKind.HoverRemove:
                BuildCompactPreview(T("◇ 卸载预演 · SAFE REMOVE"), "#8A4444", "#EF8585", "#140808",
                    T("先核对程序原件和共享入口，确认后隔离原件，可在设置页恢复卸载"),
                    T("个人 INI、存档、日志与其他第三方插件均保持不动。"));
                break;

            case SettingsDecorKind.HoverDownload:
                BuildCompactPreview(T("↗ 下载插件 · RELEASES"), "#3E6498", "#88B8EE", "#070D16",
                    T("» » » 用默认浏览器打开 GitHub Releases 页面获取正式发行包"),
                    T("工具不自动联网下载，下载后请自行核对来源。"));
                break;

            case SettingsDecorKind.HoverCheck:
                BuildCompactPreview(T("◄((●))► 兼容性检查 · INSPECT"), "#387878", "#78CECE", "#061214",
                    T("扫描 Bin、plugins、scripts 与 mods，检查引擎与代理占用"),
                    T("纯只读扫描，不会修改或移动任何文件。"));
                break;

            case SettingsDecorKind.HoverImport:
                BuildCompactPreview(T("▚▚ 导入配置 · INI MERGE ▞▞"), "#3A8252", "#96D6A6", "#06120A",
                    T("可选单个/多个 INI 文件或整个目录，先预览差异再备份写入"),
                    T("只合流兼容配置值，保留游戏目录原有注释与其他键。"));
                break;

            case SettingsDecorKind.HoverExport:
                BuildCompactPreview(T("❖ 导出配置 · EXPORT COPY"), "#44749C", "#9AC4E8", "#070F16",
                    T("按原字节无损复制 240Hz / SR_Tweaks / SR_Coop 配置到自选目录"),
                    T("右侧可切换「全部」或「单个」模块分别导出。"));
                break;

            case SettingsDecorKind.HoverBackup:
                BuildCompactPreview(T("▣ 备份配置 · SNAPSHOT VAULT"), "#8A742E", "#D8C478", "#120F05",
                    T("把当前游戏 INI 原字节保存到 SR_Plugin\\Backups\\INI 并附带校验清单"),
                    T("大改动前随手留一份，后续随时可在「恢复备份」里回滚。"));
                break;

            case SettingsDecorKind.HoverRestore:
                BuildCompactPreview(T("◄◄ 恢复备份 · [◎══◎] REWIND"), "#3C7E82", "#7CD0CC", "#061214",
                    T("按时间列出手动、旧版与自动备份，支持整组或单份 INI 精准恢复"),
                    T("确认恢复前会先备份当前配置，不会覆盖未选中的其他 INI。"));
                break;

            case SettingsDecorKind.HoverPackLogs:
                BuildCompactPreview(T("░▒▓ 打包日志 · LOCAL ZIP ▓▒░"), "#68589C", "#C8B4EC", "#0B0814",
                    T("调用内置收集脚本打包本地日志与环境信息，默认保存至 Feedback"),
                    T("纯本地生成 ZIP，绝不自动上传；分享前请先检查路径与联机信息。"));
                break;

            case SettingsDecorKind.HoverSendLogs:
                BuildCompactPreview(T("(( ◈ )) 发送日志 · GITHUB ISSUES"), "#466898", "#88B8EE", "#070D16",
                    T("·−· −−− ··−  仅用浏览器打开项目 Issues 页面，不上传任何本地文件"),
                    T("建议先点「打包日志」生成 ZIP，再在网页中手动附带。"));
                break;

            case SettingsDecorKind.HoverBin:
                BuildCompactPreview(T("◈ 选择游戏目录 · TARGET BIN"), "#8A742E", "#FFD700", "#120F05",
                    T("指定包含 SnowRunner.exe 的 Sources\\Bin 目录"),
                    T("配置保存、安装/卸载、导入导出、备份恢复、环境诊断、运行监测与打包日志均作用于此目录。"));
                break;
        }
    }

    void SetSettingsPill(string text, string color)
    {
        SettingsStatePill.Text = text;
        SettingsStatePill.Foreground = Ink(color);
    }

    void SetSettingsFlavor(string text, string color = "#8A8A8A")
    {
        SettingsFlavorStrip.Text = text;
        SettingsFlavorStrip.Foreground = Ink(color);
    }

    static Canvas MakeRailCanvas(string railChar, string borderCol, bool alignRight)
    {
        var canvas = new Canvas { Width = 14, ClipToBounds = true, IsHitTestVisible = false };
        var tb = Txt(string.Join("\n", Enumerable.Repeat(railChar.Trim(), 12)), borderCol, 12.5);
        tb.LineHeight = 13;
        if (alignRight) Canvas.SetRight(tb, 0);
        else Canvas.SetLeft(tb, 0);
        canvas.Children.Add(tb);
        return canvas;
    }

    string AdaptSettingsDecorBg(string bgCol)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = detailed && !sb && !ov;
        if (tokyo) return "#111726";
        if (sb && bgCol is "#050505" or "#06120A" or "#061214" or "#070D16" or "#070F16" or "#0B0814" or "#120F05" or "#140808")
            return "#14171D";
        if (ov && bgCol is "#050505" or "#06120A" or "#061214" or "#070D16" or "#070F16" or "#0B0814" or "#120F05")
            return "#1B0808";
        return bgCol;
    }

    void BuildArtBox(
        string topLeft, string hFill, string topRight,
        string midLeft, string midRight, string botLeft, string botRight,
        string borderCol, string titleCol, string bgCol,
        string asciiArt, string artCol,
        string mainLine, string mainCol,
        string subLine, string subCol,
        string badge, string badgeCol)
    {
        SettingsDecorHost.Background = Ink(AdaptSettingsDecorBg(bgCol));
        var box = new Grid();
        box.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        box.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        box.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        var top = new DockPanel { ClipToBounds = true };
        var tl = Txt(topLeft, titleCol, 12.5, true);
        var tr = Txt(topRight, borderCol, 12.5);
        var bdg = Txt(" " + badge + " ", badgeCol, 11.5, true);
        var tm = Txt(new string(hFill[0], 120), borderCol, 12.5);
        DockPanel.SetDock(tl, Dock.Left);
        DockPanel.SetDock(tr, Dock.Right);
        DockPanel.SetDock(bdg, Dock.Right);
        top.Children.Add(tl); top.Children.Add(tr); top.Children.Add(bdg); top.Children.Add(tm);
        Grid.SetRow(top, 0);

        var mid = new Grid();
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var ml = MakeRailCanvas(midLeft, borderCol, alignRight: false);
        var mr = MakeRailCanvas(midRight, borderCol, alignRight: true);
        Grid.SetColumn(ml, 0);
        Grid.SetColumn(mr, 2);

        var inner = new DockPanel { Margin = new Thickness(4, 3, 4, 3) };
        var art = Txt(asciiArt, artCol, 12);
        art.LineHeight = 14;
        art.Margin = new Thickness(2, 0, 12, 0);
        DockPanel.SetDock(art, Dock.Left);
        inner.Children.Add(art);

        var textCol = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        textCol.Children.Add(Txt(mainLine, mainCol, 13, true, true));
        var sub = Txt(subLine, subCol, 12, false, true);
        sub.Margin = new Thickness(0, 4, 0, 0);
        textCol.Children.Add(sub);
        inner.Children.Add(textCol);
        Grid.SetColumn(inner, 1);

        mid.Children.Add(ml); mid.Children.Add(inner); mid.Children.Add(mr);
        Grid.SetRow(mid, 1);

        var bot = new DockPanel { ClipToBounds = true };
        var bl = Txt(botLeft, borderCol, 12.5);
        var br = Txt(botRight, borderCol, 12.5);
        var bm = Txt(new string(hFill[0], 120), borderCol, 12.5);
        DockPanel.SetDock(bl, Dock.Left);
        DockPanel.SetDock(br, Dock.Right);
        bot.Children.Add(bl); bot.Children.Add(br); bot.Children.Add(bm);
        Grid.SetRow(bot, 2);

        box.Children.Add(top); box.Children.Add(mid); box.Children.Add(bot);
        SettingsDecorContent.Children.Add(box);
        AnimateReveal(box, 0, 0, 0);
    }

    void BuildSimpleBox(
        string topLeft, string hFill, string topRight,
        string midLeft, string midRight, string botLeft, string botRight,
        string borderCol, string titleCol, string bgCol,
        string mainLine, string mainCol,
        string subLine, string subCol,
        string badge, string badgeCol)
    {
        SettingsDecorHost.Background = Ink(AdaptSettingsDecorBg(bgCol));
        var box = new Grid();
        box.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        box.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        box.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        var top = new DockPanel { ClipToBounds = true };
        var tl = Txt(topLeft, titleCol, 12.5, true);
        var tr = Txt(topRight, borderCol, 12.5);
        var bdg = Txt(" " + badge + " ", badgeCol, 11.5, true);
        var tm = Txt(new string(hFill[0], 120), borderCol, 12.5);
        DockPanel.SetDock(tl, Dock.Left);
        DockPanel.SetDock(tr, Dock.Right);
        DockPanel.SetDock(bdg, Dock.Right);
        top.Children.Add(tl); top.Children.Add(tr); top.Children.Add(bdg); top.Children.Add(tm);
        Grid.SetRow(top, 0);

        var mid = new Grid();
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var ml = MakeRailCanvas(midLeft, borderCol, alignRight: false);
        var mr = MakeRailCanvas(midRight, borderCol, alignRight: true);
        Grid.SetColumn(ml, 0);
        Grid.SetColumn(mr, 2);

        var textCol = new StackPanel { Margin = new Thickness(6, 4, 6, 4) };
        textCol.Children.Add(Txt(mainLine, mainCol, 13, true, true));
        var sub = Txt(subLine, subCol, 12, false, true);
        sub.Margin = new Thickness(0, 3, 0, 0);
        textCol.Children.Add(sub);
        Grid.SetColumn(textCol, 1);

        mid.Children.Add(ml); mid.Children.Add(textCol); mid.Children.Add(mr);
        Grid.SetRow(mid, 1);

        var bot = new DockPanel { ClipToBounds = true };
        var bl = Txt(botLeft, borderCol, 12.5);
        var br = Txt(botRight, borderCol, 12.5);
        var bm = Txt(new string(hFill[0], 120), borderCol, 12.5);
        DockPanel.SetDock(bl, Dock.Left);
        DockPanel.SetDock(br, Dock.Right);
        bot.Children.Add(bl); bot.Children.Add(br); bot.Children.Add(bm);
        Grid.SetRow(bot, 2);

        box.Children.Add(top); box.Children.Add(mid); box.Children.Add(bot);
        SettingsDecorContent.Children.Add(box);
        AnimateReveal(box, 0, 0, 0);
    }

    void BuildCompactPreview(string title, string borderCol, string titleCol, string bgCol, string line1, string line2)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = detailed && !sb && !ov;
        string effBorder = tokyo ? "#3B4C73" : sb ? "#4A4E56" : ov ? "#7A2828" : borderCol;
        string effMain = tokyo ? "#DCE6FF" : sb ? "#D0D4DC" : ov ? "#F0D0D0" : "#DCDCDC";
        string effSub = tokyo ? "#8FA0CC" : sb ? "#8E949E" : ov ? "#C08C8C" : "#929292";
        string effBadge = tokyo ? "#7AA2F7" : sb ? "#8E949E" : ov ? "#D08888" : "#888888";
        BuildSimpleBox($"╭─ {title} ", "─", "╮", "│ ", " │", "╰", "╯",
            effBorder, titleCol, AdaptSettingsDecorBg(bgCol),
            line1, effMain, line2, effSub, T("‹ 预览 ›"), effBadge);
    }

    void StartSettingsBusyVisual(string statusHint)
    {
        StopSettingsBusyVisual();
        ShowSettingsDecor(SettingsDecorKind.Busy, statusHint, lockBanner: true);
        SettingsBusyWave.Visibility = Visibility.Visible;
        if (!Play(StageEffect.Signal))
        {
            SettingsBusyWave.Text = " [▓▓▓░░] ";
            return;
        }
        void Tick()
        {
            settingsBusyTick++;
            SettingsBusyWave.Text = $" {BrailleFrames[settingsBusyTick % BrailleFrames.Length]} {SettingsBusyBars[settingsBusyTick % SettingsBusyBars.Length]} ";
        }
        Tick();
        settingsBusyTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(140) };
        settingsBusyTimer.Tick += (_, _) => Tick();
        settingsBusyTimer.Start();
    }

    void StopSettingsBusyVisual(bool resetBusyDecor = false)
    {
        settingsBusyTimer?.Stop();
        settingsBusyTimer = null;
        SettingsBusyWave.Visibility = Visibility.Collapsed;
        SettingsBusyWave.Text = "";
        if (resetBusyDecor && currentSettingsDecor == SettingsDecorKind.Busy)
        {
            ShowSettingsDecor(SettingsDecorKind.Welcome, lockBanner: false);
            var (flavorText, flavorCol) = DefaultSettingsFlavor();
            SetSettingsFlavor(flavorText, flavorCol);
        }
    }

    void StyleSettingsLastSavedBar()
    {
        if (SettingsLastSavedBar == null) return;
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = detailed && !sb && !ov;
        SettingsLastSavedBar.Background = Ink(sb ? "#161920" : ov ? "#1E0909" : tokyo ? "#121A2C" : "#0B1214");
        SettingsLastSavedBar.BorderBrush = Ink(sb ? "#4E5460" : ov ? "#8E3434" : tokyo ? "#3B5682" : "#2C5660");
        SettingsLastSavedTag.Foreground = Ink(sb ? "#D4D8E0" : ov ? "#FFD780" : tokyo ? "#73E2B8" : lastSavedColor);
        SettingsLastSavedPath.Foreground = Ink(sb ? "#C4C8D0" : ov ? "#F0D2D2" : tokyo ? "#DCE6FF" : "#D6E4EC");
        CopyLastSavedPathBtn.Foreground = Ink(sb ? "#FFE66D" : ov ? "#FFD780" : tokyo ? "#7DCFFF" : "#88D0F0");
        OpenLastSavedDirBtn.Foreground = Ink(sb ? "#98D8B0" : ov ? "#F0A888" : tokyo ? "#73E2B8" : "#88DC98");
    }

    void BindSettingsHover(Button button, SettingsDecorKind hoverKind, string flavor)
    {
        void Enter()
        {
            if (settingsBusy || suppressSettingsHover) return;
            SetSettingsFlavor(flavor);
            if (!settingsDecorLocked) ShowSettingsDecor(hoverKind, lockBanner: false);
        }
        button.MouseEnter += (_, _) => Enter();
        button.GotKeyboardFocus += (_, _) => Enter();
    }

    void UpdateBinBadge(string dot, string dotColor, string tag, string tagColor)
    {
        BinStateDot.Text = dot;
        BinStateDot.Foreground = Ink(dotColor);
        BinStateTag.Text = tag;
        BinStateTag.Foreground = Ink(tagColor);
    }

    void SyncSettingsChrome()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = detailed && !sb && !ov;
        SettingsRailMid.Foreground = Ink(sb ? "#2C3038" : (ov ? "#521A1A" : (tokyo ? "#25304A" : "#2E2E2E")));
        SettingsFooterBar.Background = Ink(sb ? "#0D0E10" : (ov ? "#120303" : (tokyo ? "#0D111C" : "#000000")));
        SettingsModeSeal.Text = EditingCopy ? T(" ◇ 副本模式 ")
            : ov ? T(" ▲ 666 覆盖锁定 ")
            : sb ? (pluginDetected && previewStandby ? T(" ○ 未识别预览 ") : T(" ○ 未识别插件 "))
            : PreviewWithoutPlugin ? T(" ◇ 前端预览 ")
            : T(" ⟦ 实盘通道 ⟧ ");
        SettingsModeSeal.Foreground = Ink(EditingCopy ? (tokyo ? "#7DCFFF" : CBlue)
            : ov ? "#F07878"
            : sb ? "#B0B6C0"
            : PreviewWithoutPlugin ? (tokyo ? "#7DCFFF" : "#78CECE")
            : (tokyo ? "#73E2B8" : "#82B888"));

        // 设置终端四态配色适配（未识别冷灰 / 覆盖暗红 / 东京晴夜 / 经典黑，仅改色、不改结构）
        var binRail = Ink(sb ? "#4A4E56" : (ov ? "#6E2828" : (tokyo ? "#3B4C73" : "#3C3C3C")));
        SettingsBinTopR.Foreground = SettingsBinTopRule.Foreground = SettingsBinMidL.Foreground = SettingsBinMidR.Foreground =
            SettingsBinBotL.Foreground = SettingsBinBotR.Foreground = SettingsBinBotRule.Foreground = binRail;
        SettingsBinTopTitle.Foreground = Ink(sb ? "#9CA2AC" : (ov ? "#F08888" : (tokyo ? "#7AA2F7" : "#7A7A7A")));
        SettingsBinBody.Background = Ink(sb ? "#14171C" : (ov ? "#1A0707" : (tokyo ? "#131929" : "#070707")));
        ChooseBin.Foreground = Ink(sb ? "#FFE66D" : (ov ? "#FAD975" : (tokyo ? "#FAD975" : CGold)));
        ChooseCopy.Foreground = Ink(sb ? "#8E94A0" : (ov ? "#C49090" : (tokyo ? "#7DCFFF" : "#78D8D8")));
        BinLabel.Foreground = Ink(sb ? "#B8BEC8" : (ov ? "#E6CACA" : (tokyo ? "#C4D0F2" : "#D0D0D0")));

        var tipRail = Ink(sb ? "#383C44" : (ov ? "#5C1C1C" : (tokyo ? "#27324F" : "#3E3E3E")));
        SettingsTipTopR.Foreground = SettingsTipTopRule.Foreground = SettingsTipL.Foreground = SettingsTipR.Foreground =
            SettingsTipBotL.Foreground = SettingsTipBotR.Foreground = SettingsTipBotRule.Foreground = tipRail;
        SettingsTipTitle.Foreground = Ink(sb ? "#8E949E" : (ov ? "#D87878" : (tokyo ? "#7AA2F7" : "#6E6E6E")));
        var tipFg = Ink(sb ? "#828894" : (ov ? "#B88484" : (tokyo ? "#8FA0CC" : "#7A7A7A")));
        SettingsTip1.Foreground = SettingsTip2.Foreground = SettingsTip3.Foreground = tipFg;

        SettingsHdrPlugin.Foreground = Ink(sb ? "#C8B878" : (ov ? "#E08888" : (tokyo ? "#FAD975" : "#B8A060")));
        SettingsHdrIni.Foreground = Ink(sb ? "#787E88" : (ov ? "#C87070" : (tokyo ? "#7AA2F7" : "#7EA0B8")));
        SettingsHdrLogs.Foreground = Ink(sb ? "#7C828C" : (ov ? "#B87888" : (tokyo ? "#CBA6F7" : "#9A96C4")));
        SettingsViewLbl.Foreground = Ink(sb ? "#7E848E" : (ov ? "#B88484" : (tokyo ? "#8FA0CC" : "#98A8B8")));

        // 左栏按钮保持全部可点击，仅按四态柔和区分首要入口与覆盖拦截项
        InstallPlugin.Foreground = Ink(ov ? "#A46464" : sb ? "#9CE4AE" : tokyo ? "#73E2B8" : "#88DC98");
        RepairPlugin.Foreground = Ink(ov ? "#C89898" : sb ? "#9CE4AE" : tokyo ? "#73E2B8" : "#88DC98");
        RemovePlugin.Foreground = Ink(ov ? "#A46464" : sb ? "#8E949E" : tokyo ? "#F38BA8" : "#EF8585");
        TogglePlugin.Foreground = Ink(ov ? "#C8A488" : sb ? "#A0A6B2" : tokyo ? "#FAD975" : "#D0B878");
        DownloadPlugin.Foreground = Ink(ov ? "#C8A0A8" : sb ? "#A4C6EE" : tokyo ? "#7AA2F7" : "#88B8EE");
        CheckPlugins.Foreground = Ink(ov ? "#C8B0B0" : sb ? "#98D4D4" : tokyo ? "#7DCFFF" : "#78CECE");
        ProblemHelp.Foreground = Ink(ov ? "#D4B8B8" : sb ? "#C4C8D0" : tokyo ? "#DCE6FF" : "#D8D8D8");
        OpenPlugin.Foreground = Ink(ov ? "#C8B0B0" : sb ? "#8C929E" : tokyo ? "#C4D0F2" : "#D8D8D8");
        ImportConfig.Foreground = Ink(ov ? "#A46464" : sb ? "#8C929E" : tokyo ? "#73E2B8" : "#96D6A6");
        ExportConfig.Foreground = Ink(ov ? "#D4B0B0" : sb ? "#8C929E" : tokyo ? "#7AA2F7" : "#9AC4E8");
        BackupConfig.Foreground = Ink(ov ? "#DFC080" : sb ? "#8C929E" : tokyo ? "#FAD975" : "#D8C478");
        RestoreConfig.Foreground = Ink(ov ? "#A46464" : sb ? "#8C929E" : tokyo ? "#7DCFFF" : "#7CD0CC");
        PackLogs.Foreground = Ink(ov ? "#D0A8C4" : sb ? "#9CA2AE" : tokyo ? "#CBA6F7" : "#C8B4EC");
        SendLogs.Foreground = Ink(ov ? "#C8A0A8" : sb ? "#9CA2AE" : tokyo ? "#7AA2F7" : "#88B8EE");

        ApplyImport.Background = Ink(sb ? "#22262E" : ov ? "#341212" : tokyo ? "#122B29" : "#1E1A0B");
        ApplyImport.Foreground = Ink(sb ? "#FFE66D" : ov ? "#FFD780" : tokyo ? "#73E2B8" : CGold);
        BackToBackups.Foreground = Ink(sb ? "#B8BEC8" : ov ? "#F0A898" : tokyo ? "#7DCFFF" : "#92BFFF");
        CopySettingsReportBtn.Foreground = Ink(sb ? "#A4AAB4" : ov ? "#D89898" : tokyo ? "#8FA0CC" : "#90A4B4");

        SettingsStatusLead.Foreground = Ink(sb ? "#8A909C" : (ov ? "#FF6B6B" : (tokyo ? "#FAB387" : "#B89030")));
        SettingsStatus.Foreground = Ink(sb ? "#D0D4DC" : (ov ? "#FFD700" : (tokyo ? "#7DCFFF" : CGold)));
        SettingsStatusRule.Foreground = Ink(sb ? "#31353D" : (ov ? "#5C1C1C" : (tokyo ? "#25304A" : "#2E2E2E")));
        SettingsReport.Background = Ink(sb ? "#131519" : (ov ? "#170606" : (tokyo ? "#111726" : "#070707")));
        SettingsReport.Foreground = Ink(sb ? "#B8BEC8" : (ov ? "#DFC4C4" : (tokyo ? "#C4D0F2" : "#CDCDCD")));
        SettingsReport.BorderBrush = Ink(sb ? "#383D47" : (ov ? "#5C1C1C" : (tokyo ? "#253354" : "#2E2E2E")));
        SettingsReport.CaretBrush = Ink(sb ? "#FFE66D" : (ov ? "#FFD780" : (tokyo ? "#7DCFFF" : CGold)));
        SettingsReport.SelectionBrush = Ink(sb ? "#282D37" : (ov ? "#3B1212" : (tokyo ? "#1B2945" : CGoldBg)));

        // 环境诊断左侧面板四态配色联动
        Diagnosis.Background = Ink(sb ? "#14171D" : (ov ? "#1A0707" : (tokyo ? "#111726" : "#0A0E10")));
        Diagnosis.BorderBrush = Ink(sb ? "#424752" : (ov ? "#6E2828" : (tokyo ? "#33466B" : "#2A4A4C")));
        DiagHeader.Foreground = Ink(sb ? "#D4D8E0" : (ov ? "#FFD780" : (tokyo ? "#7DCFFF" : "#78CECE")));
        DiagRule.Foreground = DiagRule2.Foreground = Ink(sb ? "#323740" : (ov ? "#521A1A" : (tokyo ? "#25304A" : "#284044")));
        DiagScopeHint.Foreground = Ink(sb ? "#A4AAB4" : (ov ? "#D0B0B0" : (tokyo ? "#A8B8DC" : "#CCCCCC")));
        ExportDiagnosis.Background = Ink(sb ? "#20252E" : (ov ? "#301212" : (tokyo ? "#122B29" : "#10282A")));
        ExportDiagnosis.Foreground = Ink(sb ? "#FFE66D" : (ov ? "#FFD780" : (tokyo ? "#73E2B8" : "#7CD0CC")));
        DiagPrivacyBox.Background = Ink(sb ? "#1E1D16" : (ov ? "#26120A" : (tokyo ? "#231A26" : "#1D160A")));
        DiagPrivacyBox.BorderBrush = Ink(sb ? "#665C38" : (ov ? "#8A4A20" : (tokyo ? "#8E6454" : "#6B5420")));
        DiagPrivacyText.Foreground = Ink(sb ? "#E8D080" : (ov ? "#F5B860" : (tokyo ? "#FAB387" : "#E8C060")));
        DiagFooterNote.Foreground = Ink(sb ? "#828894" : (ov ? "#A87878" : (tokyo ? "#7989B0" : "#9A9A9A")));
        if (Diagnosis.IsVisible && diagnosisSummary.Length > 0) RenderDiagnosisEvidence(diagnosisSummary);

        string welcomeKey = CurrentSettingsWelcomeKey();
        bool modeChanged = settingsDecorLockMode != LockMode;
        if (modeChanged || (!settingsDecorLocked && currentSettingsDecor == SettingsDecorKind.Welcome && lastWelcomeThemeKey != welcomeKey))
        {
            ShowSettingsDecor(SettingsDecorKind.Welcome, lockBanner: false);
        }
        else if (!settingsDecorLocked && currentSettingsDecor != SettingsDecorKind.Welcome)
        {
            if (tokyo) SettingsDecorHost.Background = Ink("#111726");
            else if (sb) SettingsDecorHost.Background = Ink("#121418");
            else if (ov) SettingsDecorHost.Background = Ink("#180606");
            else SettingsDecorHost.Background = Ink("#050505");
        }

        SettingsSetPrompt.Foreground = Ink(sb ? "#8A909C" : (ov ? "#FF7878" : (tokyo ? "#7DCFFF" : "#B89030")));
        if (modeChanged || (!settingsDecorLocked && currentSettingsDecor == SettingsDecorKind.Welcome))
        {
            var (flavorText, flavorCol) = DefaultSettingsFlavor();
            SetSettingsFlavor(flavorText, flavorCol);
        }
        else
        {
            SettingsFlavorStrip.Foreground = Ink(sb ? "#8A909C" : (ov ? "#C48A8A" : (tokyo ? "#8FA0CC" : "#8A8A8A")));
        }
        SyncSettingsFrontendPreviewButton();
        SettingsHelpBtn.Foreground = Ink(sb ? "#9EA4AE" : (ov ? "#C88888" : (tokyo ? "#8FA0CC" : "#949494")));
        StyleSettingsLastSavedBar();
    }
}
