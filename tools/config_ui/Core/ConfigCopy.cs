using System.IO;

// Only the editor can opt into a relocated copy. A copy never supplies a game or installation target.
sealed class ConfigCopy
{
    public string Root { get; }
    (string Path, string Id, string Receipt)? identity;

    public ConfigCopy(string directory)
    {
        Root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(directory));
        PluginTools.Writable(Root, this);
    }

    internal void Verify(string path, string id, string receipt)
    {
        identity ??= (path, id, receipt);
        if (identity.Value != (path, id, receipt))
            throw new IOException(T("副本引擎或登记凭据已变化，请重新打开。"));
    }

    internal ConfigLayout Layout() => PluginTools.DedicatedConfig(Root, PluginTools.Writable(Root, this));
    internal SaveStore Store() => new(Root, this);
    internal Draft Read() => new(Root, this);

    internal async Task<Draft?> OpenAsync(Func<string, SavePlan, Task<bool>> confirm)
    {
        var store = Store();
        foreach (string group in store.Groups(true))
        {
            var plan = store.Preview(group, true);
            if (!await confirm(group, plan)) return null;
            store.Recover(group, plan);
        }
        store.RequireNoPending();
        return Read();
    }

    internal string Save(SavePlan plan)
    {
        var store = Store();
        string backup = store.Commit(plan) ?? throw new IOException(T("没有可写入的改动。"));
        return backup + "\n" + store.DifferenceResult;
    }
}
