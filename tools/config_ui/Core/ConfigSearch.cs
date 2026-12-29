using System.Numerics;
using System.Text;

sealed class SearchDocument
{
    public readonly string PrimaryNorm;
    public readonly string SecondaryNorm;
    public readonly string[] PrimaryItems;
    public readonly string[] AsciiWords;
    public readonly ulong PrimaryConcepts;
    public readonly ulong AllConcepts;

    public SearchDocument(string primaryNorm, string secondaryNorm, string[] primaryItems,
        string[] asciiWords, ulong primaryConcepts, ulong allConcepts)
    {
        PrimaryNorm = primaryNorm;
        SecondaryNorm = secondaryNorm;
        PrimaryItems = primaryItems;
        AsciiWords = asciiWords;
        PrimaryConcepts = primaryConcepts;
        AllConcepts = allConcepts;
    }
}

static class ConfigSearch
{
    sealed record QueryToken(string Text, bool IsAscii, ulong ConceptMask, bool IsFromSegment);
    sealed record ParsedQuery(string Norm, QueryToken[] ExplicitTokens, QueryToken[] AllTokens, bool HasMultiGroups);

    // 常见简繁/异体字与高频误字归一化（仅用于搜索索引与查询比对，不改显示文案）
    static readonly Dictionary<char, char> CharMap = new()
    {
        ['档'] = '挡', ['檔'] = '挡', ['剎'] = '刹', ['懸'] = '悬', ['掛'] = '挂',
        ['輪'] = '轮', ['車'] = '车', ['絞'] = '绞', ['盤'] = '盘', ['動'] = '动',
        ['驅'] = '驱', ['連'] = '连', ['機'] = '机', ['鎖'] = '锁', ['鬆'] = '松',
        ['衝'] = '冲', ['減'] = '减', ['損'] = '损', ['傷'] = '伤', ['貨'] = '货',
        ['輛'] = '辆', ['離'] = '离', ['開'] = '开', ['關'] = '关', ['閉'] = '闭',
        ['啟'] = '启', ['強'] = '强', ['彈'] = '弹', ['轉'] = '转', ['彎'] = '弯',
        ['換'] = '换', ['雙'] = '双', ['單'] = '单', ['網'] = '网', ['絡'] = '络',
        ['幀'] = '帧', ['頻'] = '频', ['鏡'] = '镜', ['頭'] = '头', ['視'] = '视',
        ['攝'] = '摄', ['樹'] = '树', ['橋'] = '桥', ['鋪'] = '铺', ['裝'] = '装',
        ['緩'] = '缓', ['壓'] = '压', ['縮'] = '缩', ['滯'] = '滞', ['穩'] = '稳',
        ['傾'] = '倾', ['側'] = '侧', ['劃'] = '划', ['濕'] = '湿', ['凍'] = '冻',
        ['結'] = '结', ['鏈'] = '链', ['繩'] = '绳', ['鉤'] = '钩', ['擺'] = '摆',
        ['搖'] = '摇', ['頓'] = '顿', ['轍'] = '辙', ['錄'] = '录', ['記'] = '记',
        ['誌'] = '志', ['鍵'] = '键', ['熱'] = '热', ['載'] = '载', ['設'] = '设',
        ['數'] = '数', ['據'] = '据', ['臺'] = '台', ['裡'] = '里', ['裏'] = '里',
        ['飄'] = '飘', ['渦'] = '涡', ['氣'] = '气'
    };

    // 常见口语虚词（整句拆词时跳过，避免“车太飘”“怎么省油”被无意义虚词卡死）
    static readonly HashSet<string> FillerTerms =
    [
        "怎么", "如何", "为什么", "为啥", "能不能", "可以", "想要", "希望", "请问", "总是", "老是", "容易",
        "一下", "一个", "有点", "比较", "非常", "特别", "调整", "修改", "设置", "功能", "开关", "选项", "参数",
        "太", "很", "好", "的", "了", "老", "总", "把", "让", "使", "被", "会", "要", "一",
        "how", "to", "the", "is", "are", "for", "of", "in", "on", "with", "and", "or", "a", "an",
        "make", "change", "set", "setting", "settings", "option", "options", "toggle", "feature", "enable", "disable"
    ];

    // 领域近义词与相关概念群（最多 64 组，使用 ulong 位图 O(1) 匹配）
    static readonly string[][] ConceptGroups =
    [
        // 0: 动力与扭矩
        ["动力", "扭矩", "扭力", "马力", "有劲", "更有劲", "没劲", "乏力", "提速", "加速", "起步", "爬坡", "上坡", "推力", "驱动", "油门", "给油", "冲劲", "发肉", "torque", "drive", "power", "accel", "launch", "throttle"],
        // 1: 极速与限速
        ["极速", "最高车速", "最高速", "限速", "超速", "调速", "车速", "overspeed", "governor", "topspeed"],
        // 2: 换挡与变速箱
        ["换挡", "变挡", "升挡", "降挡", "退挡", "跳挡", "挂挡", "自动挡", "变速箱", "离合", "变矩器", "顿挫", "窜车", "卡挡", "憋熄火", "低速挡", "低挡", "高速挡", "高挡", "shift", "gear", "downshift", "upshift", "lowrange", "torqueconverter", "clutch"],
        // 3: 四驱
        ["四驱", "全驱", "全时四驱", "分时四驱", "自动四驱", "分动箱", "托森", "awd", "4wd", "4x4", "torsen"],
        // 4: 差速锁
        ["差速锁", "差速", "差速器", "硬锁", "自锁", "限滑", "无锁", "锁止", "difflock", "lsd"],
        // 5: 刹车与手刹
        ["刹车", "脚刹", "制动", "手刹", "驻车", "抱死", "刹不住", "刹停", "溜坡", "brake", "handbrake"],
        // 6: 发动机制动与滑行缓速
        ["发动机制动", "引擎制动", "松油", "收油", "减速", "滑行", "溜车", "缓速器", "反拖", "下坡控速", "enginebrake", "retarder", "coast"],
        // 7: 油耗与燃油
        ["油耗", "耗油", "省油", "费油", "不耗油", "无限油", "燃油", "汽油", "柴油", "油箱", "油量", "没油", "fuel", "gas"],
        // 8: 碰撞伤害与免伤
        ["伤害", "掉血", "扣血", "损伤", "受损", "减伤", "免伤", "无敌", "不掉血", "不扣血", "锁血", "耐撞", "炸车", "暴毙", "爆胎", "炸悬架", "撞车", "撞击", "碰撞", "剐蹭", "擦碰", "弹飞", "撞墙", "碎石", "杂物", "damage", "impact", "crash", "debris", "god"],
        // 9: 进水损伤与涉水熄火
        ["进水", "涉水", "淹水", "淹车", "过河", "渡河", "进气口", "进气喉", "涉水喉", "waterdamage", "flood", "snorkel"],
        // 10: 水体阻力、浮力与划水
        ["水阻", "水流", "急流", "浮力", "漂浮", "浮起", "下沉", "扎头", "划水", "水中推进", "水中", "过水", "入水", "深水", "浅水", "水深", "过河", "涉水", "water", "buoyancy", "float", "paddle", "river"],
        // 11: 泥地、雪地与陷车
        ["泥地", "烂泥", "深泥", "浅泥", "泥坑", "泥潭", "泥雪", "雪地", "深雪", "泥阻", "泥深", "泥中", "过泥", "入泥", "挖泥", "刨泥", "陷车", "深陷", "卡泥", "mud", "snow", "dig", "bog"],
        // 12: 车辙与土壤
        ["车辙", "浅车辙", "压辙", "出辙", "土壤", "干土", "rut", "soil"],
        // 13: 冰面与薄冰
        ["冰面", "薄冰", "浮冰", "结冰", "冰雪", "滑冰", "压碎", "冰裂", "裂冰", "防滑链", "ice"],
        // 14: 悬挂、减震与弹簧
        ["悬挂", "悬架", "减震", "减振", "避震", "弹簧", "阻尼", "压缩阻尼", "回弹阻尼", "刚度", "硬度", "颠簸", "碎震", "弹跳", "触底", "限位", "缓冲块", "塌腰", "预载", "黏弹", "suspension", "susp", "spring", "damper", "damping", "bumpstop", "zener"],
        // 15: 车架、防倾、调平与防翻
        ["车架", "大梁", "扭转", "防倾杆", "侧倾", "天棚", "调平", "摆平", "扶正", "晃动", "甩晃", "摇摆", "翻车", "侧翻", "倾覆", "防翻", "防翻车", "不翻车", "swaybar", "skyhook", "frame", "levelassist", "rollover"],
        // 16: 转向与方向盘
        ["转向", "转弯", "拐弯", "方向盘", "打方向", "打舵", "舵角", "铰接", "折腰", "空中转向", "steer", "turn", "articulated", "airsteer"],
        // 17: 过弯侧滑、漂移与抓地摩擦
        ["过弯", "侧滑", "漂移", "甩尾", "打滑", "发飘", "太飘", "发漂", "打飘", "失控", "抓地", "抓地力", "摩擦", "摩擦力", "防滑", "柏油", "铺装路", "公路", "高速路", "corner", "drift", "slip", "grip", "friction", "asphalt", "highway"],
        // 18: 越坎、底盘防卡与土坡
        ["越坎", "过坎", "沟坎", "台阶", "坑沿", "底盘", "护板", "防卡", "卡底", "托底", "防陷", "磕碰", "磕头", "土坡", "陡坡", "山坡", "斜坡", "偏航", "跑偏", "地形", "terrain", "skid", "slope", "chassis"],
        // 19: 接缝、桥梁与静态岩石
        ["桥缝", "接缝", "木桥", "桥面", "水泥板", "岩石", "石头", "静态材质", "肥皂", "seam", "bridge", "static", "rock"],
        // 20: 树木、植物与可破坏物
        ["倒木", "小倒木", "树干", "树木", "大树", "树苗", "灌木", "树枝", "植物", "护栏", "围栏", "可破坏", "tree", "plant", "breakable", "fallentree"],
        // 21: 绞盘与钢丝绳
        ["绞盘", "钢丝绳", "收绳", "收线", "拉绳", "断绳", "不断绳", "快速绞盘", "选点", "拉力", "拉不动", "winch", "reel", "rope", "snap"],
        // 22: 吊机、吊车与液压
        ["吊机", "吊车", "吊臂", "起重机", "抬臂", "抬杆", "挂货", "支腿", "液压", "crane", "hydraulic", "lift"],
        // 23: 拖车、挂车与半挂
        ["拖车", "拖行", "被拖", "牵引", "挂车", "半挂", "鞍座", "脱挂", "不脱挂", "自动脱离", "脱离", "背车", "循迹", "切内弯", "tow", "trailer", "saddle", "detach"],
        // 24: 货物与回收
        ["货物", "货箱", "散货", "原木", "打包", "解包", "不解包", "散落", "掉货", "落货", "回收", "复原", "回车库", "保留货物", "cargo", "unpack", "recover"],
        // 25: 熄火与倾斜角
        ["熄火", "不熄火", "侧翻熄火", "倾斜熄火", "倾斜", "侧倾角", "stall", "tilt"],
        // 26: 物理休眠与悬空唤醒
        ["休眠", "唤醒", "悬空", "冻结", "浮空", "sleep", "wake"],
        // 27: 镜头与视角
        ["镜头", "视角", "相机", "摄像机", "第一人称", "第三人称", "驾驶室", "跟随", "平滑", "避障", "穿墙", "穿模", "遮挡", "闪黑", "头晕", "拉近", "camera", "view", "cockpit", "fov"],
        // 28: 物理步频与帧率
        ["物理", "步频", "频率", "帧率", "刷新率", "子步", "流畅", "细腻", "低帧", "cpu", "hz", "fps", "240hz", "physics", "substep", "core"],
        // 29: 轮胎与胎压胎径
        ["轮胎", "车轮", "大胎", "巨轮", "胎径", "胎压", "胎壁", "轮毂", "软胎", "wheel", "tire", "tyre", "rim"],
        // 30: 侦察车
        ["侦察车", "小车", "越野车", "吉普", "scout"],
        // 31: 风阻与行驶阻力
        ["风阻", "空气阻力", "行驶阻力", "迎风", "roadload", "aero"],
        // 32: 联机网络与弱网防掉线
        ["联机", "多人", "合作", "队友", "好友", "房主", "客机", "网络", "网速", "延迟", "高延迟", "弱网", "丢包", "卡顿", "掉线", "断线", "断连", "闪退", "炸房", "互踢", "带宽", "发包", "缓冲", "拥塞", "coop", "multiplayer", "mp", "net", "network", "ping", "lag", "packet", "drop"],
        // 33: 联机同步与远车插值
        ["同步", "插值", "远车", "跳帧", "瞬移", "拖尾", "抽搐", "背车", "所有权", "抢权", "sync", "interp", "teleport", "desync", "ownership"],
        // 34: 联机监测与诊断
        ["联机监测", "监测", "诊断", "探针", "汇总", "diag", "monitor", "probe"],
        // 35: 日志与容量轮转
        ["日志", "记录", "历史", "容量", "空间", "清理", "轮转", "事件日志", "log", "history", "mib"],
        // 36: 黑匣子与抓拍
        ["黑匣子", "抓拍", "快照", "异常", "现场", "自动导出", "导出", "capture", "snapshot", "incident", "blackbox"],
        // 37: 快捷键与热重载
        ["快捷键", "热键", "按键", "提示音", "静音", "声音", "热重载", "重载", "重读", "hotkey", "reload", "beep", "f8", "f9", "f10", "f11", "f12"]
    ];

    static readonly Dictionary<string, ulong> ExactTermConcepts = [];
    static readonly (string Term, ulong Mask, bool IsAscii)[] AllConceptTerms;
    static readonly (string Term, ulong Mask)[] CjkConceptTermsDesc;
    static readonly (string Term, ulong Mask)[] AsciiConceptTerms;
    static readonly string[] FillerTermsDesc;

    static ConfigSearch()
    {
        if (ConceptGroups.Length > 64)
            throw new InvalidOperationException("ConceptGroups exceeds 64-bit bitmask capacity");

        var termMap = new Dictionary<string, ulong>(StringComparer.Ordinal);
        for (int i = 0; i < ConceptGroups.Length; i++)
        {
            ulong bit = 1UL << i;
            foreach (var raw in ConceptGroups[i])
            {
                string norm = Normalize(raw);
                if (norm.Length == 0) continue;
                termMap[norm] = termMap.GetValueOrDefault(norm) | bit;
            }
        }
        foreach (var (term, mask) in termMap)
            ExactTermConcepts[term] = mask;

        AllConceptTerms = termMap.Select(kv => (kv.Key, kv.Value, IsAsciiWord(kv.Key))).ToArray();
        CjkConceptTermsDesc = AllConceptTerms
            .Where(t => !t.IsAscii && t.Term.Length >= 2)
            .OrderByDescending(t => t.Term.Length)
            .Select(t => (t.Term, t.Mask))
            .ToArray();
        AsciiConceptTerms = AllConceptTerms
            .Where(t => t.IsAscii)
            .Select(t => (t.Term, t.Mask))
            .ToArray();
        FillerTermsDesc = FillerTerms
            .Select(Normalize)
            .Where(s => s.Length > 0)
            .Distinct(StringComparer.Ordinal)
            .OrderByDescending(s => s.Length)
            .ToArray();
    }

    public static string Normalize(string? text)
    {
        if (string.IsNullOrWhiteSpace(text)) return "";
        var sb = new StringBuilder(text.Length);
        bool prevSpace = true;
        foreach (char raw in text)
        {
            char c = raw;
            if (c == '\u3000') c = ' ';
            else if (c is >= '\uFF01' and <= '\uFF5E') c = (char)(c - 0xFEE0);

            if (char.IsWhiteSpace(c))
            {
                if (!prevSpace) { sb.Append(' '); prevSpace = true; }
                continue;
            }

            c = char.ToLowerInvariant(c);
            if (CharMap.TryGetValue(c, out char mapped)) c = mapped;
            sb.Append(c);
            prevSpace = false;
        }
        if (sb.Length > 0 && sb[^1] == ' ') sb.Length--;
        return sb.ToString();
    }

    static bool IsAsciiWord(string s)
    {
        if (s.Length == 0) return false;
        foreach (char c in s)
        {
            if (c > 127 || (!char.IsLetterOrDigit(c) && c != '_')) return false;
        }
        return true;
    }

    static bool ContainsCjk(string s)
    {
        foreach (char c in s)
        {
            if (c is >= '\u4E00' and <= '\u9FFF') return true;
        }
        return false;
    }

    static IEnumerable<string> SplitAsciiTokens(string raw)
    {
        var sb = new StringBuilder();
        var whole = new StringBuilder();
        for (int i = 0; i < raw.Length; i++)
        {
            char c = raw[i];
            if (c <= 127 && char.IsLetterOrDigit(c))
            {
                whole.Append(char.ToLowerInvariant(c));
                bool boundary = sb.Length > 0 && (
                    (char.IsUpper(c) && char.IsLower(raw[i - 1])) ||
                    (char.IsDigit(c) != char.IsDigit(raw[i - 1])));
                if (boundary)
                {
                    yield return sb.ToString();
                    sb.Clear();
                }
                sb.Append(char.ToLowerInvariant(c));
            }
            else
            {
                if (sb.Length > 0) { yield return sb.ToString(); sb.Clear(); }
                if (whole.Length > 0) { yield return whole.ToString(); whole.Clear(); }
            }
        }
        if (sb.Length > 0) yield return sb.ToString();
        if (whole.Length > 0) yield return whole.ToString();
    }

    static ulong ExtractConcepts(string normText, HashSet<string> asciiWords)
    {
        ulong mask = 0;
        if (normText.Length == 0) return 0;
        foreach (var (term, bit, isAscii) in AllConceptTerms)
        {
            if (isAscii)
            {
                if (asciiWords.Contains(term) || (term.Length >= 4 && normText.Contains(term, StringComparison.Ordinal)))
                    mask |= bit;
            }
            else if (normText.Contains(term, StringComparison.Ordinal))
            {
                mask |= bit;
            }
        }
        return mask;
    }

    public static SearchDocument BuildDocument(IEnumerable<string?> primaryParts, IEnumerable<string?> secondaryParts)
    {
        var primaryItems = new List<string>();
        var asciiSet = new HashSet<string>(StringComparer.Ordinal);
        var primarySb = new StringBuilder();
        foreach (var raw in primaryParts)
        {
            if (string.IsNullOrWhiteSpace(raw)) continue;
            foreach (var tok in SplitAsciiTokens(raw))
                if (tok.Length >= 2) asciiSet.Add(tok);
            string norm = Normalize(raw);
            if (norm.Length == 0) continue;
            primaryItems.Add(norm);
            if (primarySb.Length > 0) primarySb.Append(' ');
            primarySb.Append(norm);
        }

        var secondarySb = new StringBuilder();
        foreach (var raw in secondaryParts)
        {
            if (string.IsNullOrWhiteSpace(raw)) continue;
            foreach (var tok in SplitAsciiTokens(raw))
                if (tok.Length >= 3) asciiSet.Add(tok);
            string norm = Normalize(raw);
            if (norm.Length == 0) continue;
            if (secondarySb.Length > 0) secondarySb.Append(' ');
            secondarySb.Append(norm);
        }

        string primaryNorm = primarySb.ToString();
        string secondaryNorm = secondarySb.ToString();
        string allNorm = secondaryNorm.Length == 0 ? primaryNorm : primaryNorm + " " + secondaryNorm;
        var primaryAscii = new HashSet<string>(StringComparer.Ordinal);
        foreach (var item in primaryItems)
            foreach (var tok in SplitAsciiTokens(item))
                if (tok.Length >= 2) primaryAscii.Add(tok);

        ulong primaryConcepts = ExtractConcepts(primaryNorm, primaryAscii);
        ulong allConcepts = primaryConcepts | ExtractConcepts(allNorm, asciiSet);
        return new SearchDocument(primaryNorm, secondaryNorm, primaryItems.Distinct(StringComparer.Ordinal).ToArray(),
            asciiSet.ToArray(), primaryConcepts, allConcepts);
    }

    static ulong LookupTokenConcept(string token, bool isAscii)
    {
        if (ExactTermConcepts.TryGetValue(token, out ulong exact)) return exact;
        if (isAscii)
        {
            // 对英文拼写轻微错误尝试容错匹配概念词（如 "torqe" -> "torque"）
            if (token.Length >= 4)
            {
                int maxDist = token.Length >= 6 ? 2 : 1;
                ulong fuzzyMask = 0;
                int bestDist = maxDist + 1;
                foreach (var (term, bit) in AsciiConceptTerms)
                {
                    if (term.Length < 4 || Math.Abs(term.Length - token.Length) > maxDist) continue;
                    int d = DamerauLevenshtein(token, term, maxDist);
                    if (d < bestDist)
                    {
                        bestDist = d;
                        fuzzyMask = bit;
                    }
                    else if (d == bestDist && d <= maxDist)
                    {
                        fuzzyMask |= bit;
                    }
                }
                if (bestDist <= maxDist) return fuzzyMask;
            }
            return 0;
        }

        // 中文词组若包含已知概念词（且本身不是整词），聚合命中的概念位
        ulong mask = 0;
        if (token.Length >= 3)
        {
            foreach (var (term, bit) in CjkConceptTermsDesc)
            {
                if (term.Length <= token.Length && token.Contains(term, StringComparison.Ordinal))
                    mask |= bit;
            }
        }
        return mask;
    }

    static List<string> SegmentCjkPhrase(string phrase)
    {
        var result = new List<string>();
        var leftover = new StringBuilder();
        int i = 0;
        while (i < phrase.Length)
        {
            string? hit = null;
            foreach (var (term, _) in CjkConceptTermsDesc)
            {
                if (i + term.Length <= phrase.Length &&
                    phrase.AsSpan(i, term.Length).SequenceEqual(term.AsSpan()))
                {
                    hit = term;
                    break;
                }
            }
            if (hit != null)
            {
                if (leftover.Length > 0)
                {
                    string rem = leftover.ToString();
                    if (!FillerTerms.Contains(rem)) result.Add(rem);
                    leftover.Clear();
                }
                result.Add(hit);
                i += hit.Length;
                continue;
            }

            string? filler = null;
            foreach (var f in FillerTermsDesc)
            {
                if (i + f.Length <= phrase.Length &&
                    phrase.AsSpan(i, f.Length).SequenceEqual(f.AsSpan()))
                {
                    filler = f;
                    break;
                }
            }
            if (filler != null)
            {
                if (leftover.Length > 0)
                {
                    string rem = leftover.ToString();
                    if (!FillerTerms.Contains(rem)) result.Add(rem);
                    leftover.Clear();
                }
                i += filler.Length;
                continue;
            }

            leftover.Append(phrase[i]);
            i++;
        }
        if (leftover.Length > 0)
        {
            string rem = leftover.ToString();
            if (!FillerTerms.Contains(rem)) result.Add(rem);
        }
        return result;
    }

    static ParsedQuery ParseQuery(string raw)
    {
        string norm = Normalize(raw);
        if (norm.Length == 0)
            return new ParsedQuery("", [], [], false);

        var rawParts = norm.Split([' ', ',', '，', '、', '/', '+', '-', '·', '|', ';', '；'],
            StringSplitOptions.RemoveEmptyEntries);
        var explicitTokens = new List<QueryToken>();
        var allTokens = new List<QueryToken>();

        foreach (var part in rawParts)
        {
            if (FillerTerms.Contains(part) && rawParts.Length > 1) continue;
            bool ascii = IsAsciiWord(part);
            ulong directMask = LookupTokenConcept(part, ascii);
            explicitTokens.Add(new QueryToken(part, ascii, directMask, false));

            if (!ascii && ContainsCjk(part) && part.Length >= 3 && !ExactTermConcepts.ContainsKey(part))
            {
                var segments = SegmentCjkPhrase(part);
                if (segments.Count > 1 || (segments.Count == 1 && segments[0] != part))
                {
                    foreach (var seg in segments)
                    {
                        bool segAscii = IsAsciiWord(seg);
                        allTokens.Add(new QueryToken(seg, segAscii, LookupTokenConcept(seg, segAscii), true));
                    }
                    continue;
                }
            }
            allTokens.Add(new QueryToken(part, ascii, directMask, false));
        }

        if (allTokens.Count == 0) allTokens.AddRange(explicitTokens);
        return new ParsedQuery(norm, explicitTokens.ToArray(), allTokens.ToArray(), rawParts.Length > 1);
    }

    static bool IsTightSubsequence(string needle, string haystack)
    {
        if (needle.Length < 2 || needle.Length > haystack.Length) return false;
        int ni = 0;
        int first = -1;
        int last = -1;
        for (int hi = 0; hi < haystack.Length && ni < needle.Length; hi++)
        {
            if (haystack[hi] == needle[ni])
            {
                if (first < 0) first = hi;
                last = hi;
                ni++;
            }
        }
        if (ni != needle.Length) return false;
        int span = last - first + 1;
        return span <= Math.Max(needle.Length * 2, needle.Length + 3);
    }

    static bool MatchesCjkCoverage(string needle, string haystack)
    {
        if (needle.Length < 2 || haystack.Length < 2) return false;
        int matched = 0;
        int cjkCount = 0;
        var seen = new HashSet<char>();
        foreach (char c in needle)
        {
            if (c < '\u4E00' || c > '\u9FFF') continue;
            if (!seen.Add(c)) continue;
            cjkCount++;
            if (haystack.IndexOf(c) >= 0) matched++;
        }
        if (cjkCount < 2) return false;
        return matched >= 2 && (double)matched / cjkCount >= 0.65;
    }

    static int DamerauLevenshtein(string a, string b, int maxDist)
    {
        int n = a.Length, m = b.Length;
        if (Math.Abs(n - m) > maxDist) return maxDist + 1;
        if (n == 0) return m;
        if (m == 0) return n;

        Span<int> prev2 = stackalloc int[m + 1];
        Span<int> prev1 = stackalloc int[m + 1];
        Span<int> curr = stackalloc int[m + 1];
        for (int j = 0; j <= m; j++) prev1[j] = j;

        for (int i = 1; i <= n; i++)
        {
            curr[0] = i;
            int rowMin = curr[0];
            for (int j = 1; j <= m; j++)
            {
                int cost = a[i - 1] == b[j - 1] ? 0 : 1;
                int del = prev1[j] + 1;
                int ins = curr[j - 1] + 1;
                int sub = prev1[j - 1] + cost;
                int best = Math.Min(Math.Min(del, ins), sub);
                if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
                    best = Math.Min(best, prev2[j - 2] + cost);
                curr[j] = best;
                if (best < rowMin) rowMin = best;
            }
            if (rowMin > maxDist) return maxDist + 1;
            prev1.CopyTo(prev2);
            curr.CopyTo(prev1);
        }
        return prev1[m];
    }

    static int ScoreToken(SearchDocument doc, QueryToken token)
    {
        string t = token.Text;
        if (t.Length == 0) return 0;

        int score = 0;
        if (doc.PrimaryNorm.Contains(t, StringComparison.Ordinal))
        {
            score = 320;
            foreach (var item in doc.PrimaryItems)
            {
                if (item == t) { score = 460; break; }
                if (item.StartsWith(t, StringComparison.Ordinal)) score = Math.Max(score, 390);
            }
        }
        else if (doc.SecondaryNorm.Contains(t, StringComparison.Ordinal))
        {
            score = 210;
        }

        if (token.ConceptMask != 0)
        {
            ulong priHit = doc.PrimaryConcepts & token.ConceptMask;
            ulong allHit = doc.AllConcepts & token.ConceptMask;
            if (priHit != 0)
                score = Math.Max(score, 195 + Math.Min(BitOperations.PopCount(priHit) * 15, 45));
            else if (allHit != 0)
                score = Math.Max(score, 145 + Math.Min(BitOperations.PopCount(allHit) * 12, 36));
        }

        if (score > 0) return score;

        // 模糊匹配：仅在未直接命中与未语义命中时启用
        if (token.IsAscii)
        {
            if (t.Length >= 3)
            {
                int maxDist = t.Length >= 6 ? 2 : 1;
                int bestDist = maxDist + 1;
                foreach (var w in doc.AsciiWords)
                {
                    if (w.Length < 3 || Math.Abs(w.Length - t.Length) > maxDist) continue;
                    int d = DamerauLevenshtein(t, w, maxDist);
                    if (d < bestDist) bestDist = d;
                }
                if (bestDist <= maxDist)
                    return 165 - bestDist * 35;

                // 驼峰/缩写子序列（例如 "drvtq" -> "drivetorque"）
                foreach (var item in doc.PrimaryItems)
                {
                    if (IsAsciiWord(item) && IsTightSubsequence(t, item))
                        return 130;
                }
            }
            return 0;
        }

        // 中文模糊匹配：有序紧凑子序列（如 "松油减速" -> "松油后减速"）或高覆盖率字符重叠
        if (t.Length >= 2)
        {
            foreach (var item in doc.PrimaryItems)
            {
                if (IsTightSubsequence(t, item)) return 165;
            }
            foreach (var item in doc.PrimaryItems)
            {
                if (MatchesCjkCoverage(t, item)) return 120;
            }
        }

        return 0;
    }

    static (int StrictScore, int RelaxedScore) Evaluate(SearchDocument doc, ParsedQuery q)
    {
        if (q.Norm.Length == 0) return (1, 1);

        int directWhole = 0;
        if (doc.PrimaryNorm.Contains(q.Norm, StringComparison.Ordinal))
        {
            directWhole = 1000;
            foreach (var item in doc.PrimaryItems)
            {
                if (item == q.Norm) { directWhole = 1300; break; }
                if (item.StartsWith(q.Norm, StringComparison.Ordinal)) directWhole = Math.Max(directWhole, 1120);
            }
        }
        else if (doc.SecondaryNorm.Contains(q.Norm, StringComparison.Ordinal))
        {
            directWhole = 720;
        }

        // 整串有序紧凑子序列直接奖励（如 "松油减速" 直接匹配 "松油后减速"）
        if (directWhole == 0 && q.Norm.Length >= 2 && !q.HasMultiGroups)
        {
            foreach (var item in doc.PrimaryItems)
            {
                if (IsTightSubsequence(q.Norm, item))
                {
                    directWhole = 520;
                    break;
                }
            }
        }

        var tokens = q.AllTokens;
        int matchedCount = 0;
        int tokenSum = 0;
        bool allMatched = tokens.Length > 0;
        int conceptTokensTotal = 0;
        int conceptTokensMatched = 0;
        bool allMissedAreShortCjk = true;

        foreach (var tok in tokens)
        {
            int s = ScoreToken(doc, tok);
            if (tok.ConceptMask != 0) conceptTokensTotal++;
            if (s > 0)
            {
                matchedCount++;
                tokenSum += s;
                if (tok.ConceptMask != 0) conceptTokensMatched++;
            }
            else
            {
                allMatched = false;
                if (tok.IsAscii || tok.Text.Length > 1) allMissedAreShortCjk = false;
            }
        }

        int strict = directWhole;
        if (allMatched && tokenSum > 0)
        {
            int bonus = tokens.Length > 1 ? 140 : 0;
            strict = Math.Max(strict, tokenSum + bonus);
        }
        else if (!q.HasMultiGroups && conceptTokensTotal > 0 && conceptTokensMatched == conceptTokensTotal && allMissedAreShortCjk)
        {
            // 单段中文查询里所有核心概念都命中、仅剩单字修饰词未字面出现（如“避震太硬”里“避震”命中）
            strict = Math.Max(strict, tokenSum);
        }

        int relaxed = strict;
        if (relaxed == 0 && matchedCount > 0)
        {
            // 仅作为降级二阶段回退（当严格全词命中为 0 时，允许高覆盖度部分命中）
            if (conceptTokensMatched > 0 || matchedCount * 2 >= tokens.Length)
                relaxed = tokenSum;
        }

        return (strict, relaxed);
    }

    public static int Score(SearchDocument doc, string query)
    {
        var q = ParseQuery(query);
        var (strict, relaxed) = Evaluate(doc, q);
        return strict > 0 ? strict : relaxed;
    }

    public static bool Matches(SearchDocument doc, string query) => Score(doc, query) > 0;

    public static List<T> FilterAndRank<T>(IEnumerable<T> items, Func<T, SearchDocument> selector, string query)
    {
        var q = ParseQuery(query);
        if (q.Norm.Length == 0) return items.ToList();

        var strictHits = new List<(T Item, int Score, int Order)>();
        var relaxedHits = new List<(T Item, int Score, int Order)>();
        int idx = 0;
        foreach (var item in items)
        {
            var (strict, relaxed) = Evaluate(selector(item), q);
            if (strict > 0) strictHits.Add((item, strict, idx));
            else if (relaxed > 0) relaxedHits.Add((item, relaxed, idx));
            idx++;
        }

        var chosen = strictHits.Count > 0 ? strictHits : relaxedHits;
        chosen.Sort((a, b) =>
        {
            int cmp = b.Score.CompareTo(a.Score);
            return cmp != 0 ? cmp : a.Order.CompareTo(b.Order);
        });
        return chosen.Select(x => x.Item).ToList();
    }
}
