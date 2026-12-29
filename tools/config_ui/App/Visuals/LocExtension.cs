using System.Windows;
using System.Windows.Markup;

internal static class LocalizationBindings
{
    sealed class Entry(WeakReference<DependencyObject> target, DependencyProperty property, string key)
    {
        public WeakReference<DependencyObject> Target { get; } = target;
        public DependencyProperty Property { get; } = property;
        public string Key { get; } = key;
    }

    static readonly object Sync = new();
    static readonly List<Entry> Entries = [];

    static LocalizationBindings()
    {
        L10n.LanguageChanged += OnLanguageChanged;
    }

    public static void Register(DependencyObject target, DependencyProperty property, string key)
    {
        lock (Sync)
            Entries.Add(new Entry(new WeakReference<DependencyObject>(target), property, key));
    }

    static void OnLanguageChanged()
    {
        List<Entry> snapshot;
        lock (Sync)
        {
            Entries.RemoveAll(e => !e.Target.TryGetTarget(out _));
            snapshot = [.. Entries];
        }
        foreach (var e in snapshot)
        {
            if (!e.Target.TryGetTarget(out var obj)) continue;
            var dispatcher = obj.Dispatcher;
            if (dispatcher == null || dispatcher.HasShutdownStarted || dispatcher.HasShutdownFinished) continue;
            if (dispatcher.CheckAccess())
                Apply(obj, e.Property, e.Key);
            else
                dispatcher.BeginInvoke(() => Apply(obj, e.Property, e.Key));
        }
    }

    static void Apply(DependencyObject obj, DependencyProperty prop, string key)
    {
        try { obj.SetCurrentValue(prop, L10n.T(key)); }
        catch { }
    }
}

[MarkupExtensionReturnType(typeof(string))]
public sealed class LocExtension : MarkupExtension
{
    public string Key { get; set; }

    public LocExtension() => Key = "";
    public LocExtension(string key) => Key = key ?? "";

    public override object ProvideValue(IServiceProvider serviceProvider)
    {
        if (serviceProvider?.GetService(typeof(IProvideValueTarget)) is IProvideValueTarget target &&
            target.TargetObject is DependencyObject depObj &&
            target.TargetProperty is DependencyProperty dp)
        {
            LocalizationBindings.Register(depObj, dp, Key);
        }
        return L10n.T(Key);
    }
}
