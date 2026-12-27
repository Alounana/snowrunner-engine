# A Python/cmd intermediary can pass PowerShell 7 module paths into Windows PowerShell.
# Import only the native modules in the calling script's scope. Leave PSModulePath intact.
if ($PSVersionTable.PSEdition -eq 'Desktop') {
    foreach ($srModule in 'Microsoft.PowerShell.Utility', 'Microsoft.PowerShell.Security', 'Microsoft.PowerShell.Archive') {
        Import-Module -Name "$PSHOME\Modules\$srModule\$srModule.psd1" -Scope Local -ErrorAction Stop
    }
}
