using System.IO;
using System.Windows;
using Microsoft.Win32;

public sealed record OpenFilesResult(string Directory, string[] SafeFileNames);

public interface ISystemDialogService
{
    string? PickFolder(Window? owner, string title);
    OpenFilesResult? PickFiles(Window? owner, string title, string filter, bool multiselect);
    void ShowMessage(string message, string caption);
}

public sealed class UnexpectedSystemDialogException : InvalidOperationException
{
    public string DialogKind { get; }
    public string DialogTitle { get; }
    public string LastStep { get; }
    public string EvidenceDir { get; }

    public UnexpectedSystemDialogException(string kind, string title, string lastStep, string evidenceDir)
        : base($"Unexpected system dialog in unattended test: kind={kind}, title={title}, last_step={lastStep}, evidence={evidenceDir}")
    {
        DialogKind = kind;
        DialogTitle = title;
        LastStep = lastStep;
        EvidenceDir = evidenceDir;
    }
}

public sealed class WpfSystemDialogService : ISystemDialogService
{
    public string? PickFolder(Window? owner, string title)
    {
        var picker = new OpenFolderDialog { Title = title };
        bool? ok = owner != null ? picker.ShowDialog(owner) : picker.ShowDialog();
        return ok == true ? picker.FolderName : null;
    }

    public OpenFilesResult? PickFiles(Window? owner, string title, string filter, bool multiselect)
    {
        var picker = new OpenFileDialog
        {
            Title = title,
            Filter = filter,
            Multiselect = multiselect
        };
        bool? ok = owner != null ? picker.ShowDialog(owner) : picker.ShowDialog();
        if (ok != true) return null;
        return new OpenFilesResult(Path.GetDirectoryName(picker.FileName)!, picker.SafeFileNames);
    }

    public void ShowMessage(string message, string caption)
    {
        try
        {
            EraHandoffWindow.ShowResult(message, caption);
        }
        catch (Exception)
        {
            MessageBox.Show(message, caption);
        }
    }
}

public static class SystemDialogs
{
    public static ISystemDialogService Current { get; set; } = new WpfSystemDialogService();
}
