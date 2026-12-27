using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;

public partial class EraWindow
{
    sealed record WindowPlacement(double Left, double Top, double Width, double Height, bool Maximized);

    [StructLayout(LayoutKind.Sequential)]
    struct NativeRect { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    struct MonitorInfo { public int Size; public NativeRect Monitor; public NativeRect Work; public uint Flags; }

    delegate bool MonitorEnumProc(IntPtr hMonitor, IntPtr hdc, IntPtr lprcMonitor, IntPtr dwData);

    [DllImport("user32.dll")]
    static extern bool EnumDisplayMonitors(IntPtr hdc, IntPtr lprcClip, MonitorEnumProc lpfnEnum, IntPtr dwData);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern bool GetMonitorInfoW(IntPtr hMonitor, ref MonitorInfo lpmi);

    [DllImport("user32.dll")]
    static extern IntPtr GetDC(IntPtr hWnd);

    [DllImport("user32.dll")]
    static extern int ReleaseDC(IntPtr hWnd, IntPtr hDC);

    [DllImport("gdi32.dll")]
    static extern int GetDeviceCaps(IntPtr hdc, int index);

    static List<Rect> GetMonitorWorkAreas()
    {
        double scaleX = 1.0, scaleY = 1.0;
        IntPtr hdc = GetDC(IntPtr.Zero);
        if (hdc != IntPtr.Zero)
        {
            try
            {
                int dpiX = GetDeviceCaps(hdc, 88);
                int dpiY = GetDeviceCaps(hdc, 90);
                if (dpiX > 0) scaleX = dpiX / 96.0;
                if (dpiY > 0) scaleY = dpiY / 96.0;
            }
            finally { ReleaseDC(IntPtr.Zero, hdc); }
        }
        var areas = new List<Rect>();
        try
        {
            EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, (hMon, _, _, _) =>
            {
                var info = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
                if (GetMonitorInfoW(hMon, ref info))
                {
                    double left = info.Work.Left / scaleX;
                    double top = info.Work.Top / scaleY;
                    double right = info.Work.Right / scaleX;
                    double bottom = info.Work.Bottom / scaleY;
                    if (right > left && bottom > top)
                        areas.Add(new Rect(left, top, right - left, bottom - top));
                }
                return true;
            }, IntPtr.Zero);
        }
        catch { }
        if (areas.Count == 0) areas.Add(SystemParameters.WorkArea);
        return areas;
    }

    internal static Rect ResolveWindowBounds(Rect saved, Size minSize, IReadOnlyList<Rect> workAreas, Rect primaryWorkArea)
    {
        Rect target = primaryWorkArea;
        double bestOverlap = 0;
        foreach (var area in workAreas)
        {
            if (area.Width <= 0 || area.Height <= 0) continue;
            var overlap = Rect.Intersect(saved, area);
            if (overlap.IsEmpty || overlap.Width <= 0 || overlap.Height <= 0) continue;
            double areaPixels = overlap.Width * overlap.Height;
            if (areaPixels > bestOverlap)
            {
                bestOverlap = areaPixels;
                target = area;
            }
        }
        double width = Math.Clamp(saved.Width, minSize.Width, Math.Max(minSize.Width, target.Width));
        double height = Math.Clamp(saved.Height, minSize.Height, Math.Max(minSize.Height, target.Height));
        double left = Math.Clamp(saved.Left, target.Left, Math.Max(target.Left, target.Right - width));
        double top = Math.Clamp(saved.Top, target.Top, Math.Max(target.Top, target.Bottom - height));
        return new Rect(left, top, width, height);
    }

    void RestoreWindowPlacement()
    {
        if (!host.EnablePreferencePersistence) return;
        try
        {
            if (UserDataStore.ResolvePreferenceToRead(UserDataStore.WindowPlacementFile) is not string path) return;
            using var stream = FileAccessBoundary.OpenReadShared(path);
            var placement = JsonSerializer.Deserialize<WindowPlacement>(stream);
            if (placement == null || !double.IsFinite(placement.Left) || !double.IsFinite(placement.Top) ||
                !double.IsFinite(placement.Width) || !double.IsFinite(placement.Height) ||
                placement.Width < MinWidth || placement.Height < MinHeight) return;

            var resolved = ResolveWindowBounds(
                new Rect(placement.Left, placement.Top, placement.Width, placement.Height),
                new Size(MinWidth, MinHeight),
                GetMonitorWorkAreas(),
                SystemParameters.WorkArea);
            Width = resolved.Width;
            Height = resolved.Height;
            Left = resolved.Left;
            Top = resolved.Top;
            WindowStartupLocation = WindowStartupLocation.Manual;
            if (placement.Maximized) WindowState = WindowState.Maximized;
        }
        catch (Exception) { /* A damaged preference must never prevent the UI from opening. */ }
    }

    void SaveWindowPlacement()
    {
        if (!host.EnablePreferencePersistence || !double.IsFinite(Width) || !double.IsFinite(Height)) return;
        try
        {
            var bounds = WindowState == WindowState.Normal ?
                new Rect(Left, Top, Width, Height) : RestoreBounds;
            if (bounds.Width < MinWidth || bounds.Height < MinHeight ||
                !double.IsFinite(bounds.Left) || !double.IsFinite(bounds.Top)) return;
            byte[] payload = JsonSerializer.SerializeToUtf8Bytes(new WindowPlacement(
                bounds.Left, bounds.Top, bounds.Width, bounds.Height,
                WindowState == WindowState.Maximized));
            UserDataStore.SaveNamedPreference(UserDataStore.WindowPlacementFile, payload);
        }
        catch (Exception) { /* Preference persistence is best effort. */ }
    }
}
