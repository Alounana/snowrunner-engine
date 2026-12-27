using System.IO;
using System.Text;

// Compiled only for the repository deployment command.
static class Deploy
{
    static bool Audit(Draft draft)
    {
        bool complete=true;
        foreach (var (name,file) in draft.Version!.Files) {
            var missing=file.Keys.Where(k=>k.Value.Presence=="MissingKey").Select(k=>k.Key).ToArray();
            Console.WriteLine($"[INI] {name} {file.State} missing={missing.Length} {string.Join(", ",missing)} "+draft.Files[name].Error);
            complete &= file.State=="Present" && missing.Length==0;
        }
        return complete;
    }

    static int Main(string[] args)
    {
        Console.OutputEncoding=new UTF8Encoding(false);
        try {
            if (args is not [var bin,var build,var mode,var engine,var front] || mode is not ("preview" or "apply"))
                throw new ArgumentException("请从 tools/deploy.ps1 运行");
            Dictionary<string,string> selected=new();
            if (engine!="-") selected.Add("SR_Engine.asi",engine);
            if (front!="-") selected.Add("SRConfig.exe",front);
            if (selected.Count==0) throw new IOException("没有选中产物");
            var plan=PluginTools.UpdatePrograms(bin,build,"Update",development:selected);
            bool preview=mode=="preview";
            Console.WriteLine("[程序预演] "+plan.Report);
            if (!preview) {
                var done=PluginTools.UpdatePrograms(bin,build,"Update",plan.Token,development:selected);
                Console.WriteLine("[程序结果] "+done.Report);
            }
            Console.WriteLine("待验证 · 宿主加载、游戏运行、配置实际生效");
            var draft=new Draft(bin);
            bool complete=Audit(draft);
            if (engine=="-" || preview) {
                Console.WriteLine(engine=="-"?"前端单更，配置只读":"仅预演，执行时按落盘引擎重新核对缺键");
                return plan.Partial?2:0;
            }
            bool retained=draft.Version!.Sha256!=engine;
            if (retained) {
                if (!plan.Partial || draft.Version.ReadOnly) {
                    Console.WriteLine("引擎已变化或没有可确认的兼容字段，跳过补键");
                    return 2;
                }
                Console.WriteLine("保留现有引擎，仅按其实际声明追加兼容缺键");
            }
            foreach (var value in draft.Values.Values.Where(v=>v.CanAppend && v.F.CanWrite(v.F.Default)))
                draft.Set(value,value.F.Default,true);
            if (draft.Changes.Any()) {
                var save=SavePlan.Create(draft);
                foreach (var file in save.Files)
                    if (!file.After.AsSpan().StartsWith(file.Before)) throw new IOException(file.Name);
                Console.WriteLine("[INI] 仅追加缺键，备份 "+PluginTools.ApplyConfig(save));
                complete=Audit(new Draft(bin));
            } else Console.WriteLine("[INI] 无可安全追加的键");
            if (!complete) Console.WriteLine("配置审计未通过，请用前端核对缺件、权限或个人备份");
            return complete && !plan.Partial?0:2;
        } catch (Exception e) {
            Console.Error.WriteLine(e.Message);
            return 1;
        }
    }
}
