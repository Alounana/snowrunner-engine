# Unified real Python executable resolver (skips Microsoft Store WindowsApps stub).
function Resolve-PythonExe {
    if ($env:LOCALAPPDATA) {
        $localPy = [IO.Path]::Combine($env:LOCALAPPDATA, 'Python\bin\python.exe')
        if ([IO.File]::Exists($localPy)) { return $localPy }
    }

    foreach ($name in @('python', 'python3')) {
        $cmds = @(Get-Command $name -All -ErrorAction SilentlyContinue)
        foreach ($cmd in $cmds) {
            if ($cmd.CommandType -eq 'Application' -and $cmd.Source -and ($cmd.Source -notlike '*\WindowsApps\*')) {
                return $cmd.Source
            }
        }
    }

    return 'python'
}
