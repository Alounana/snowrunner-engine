param([Parameter(Mandatory=$true)][string]$Scratch)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$before = $env:PSModulePath
. "$PSScriptRoot\..\powershell_compat.ps1"
foreach ($cmd in 'Get-FileHash','Compress-Archive','Expand-Archive','Get-Acl','Get-AuthenticodeSignature','Get-ExecutionPolicy') {
    $null = Get-Command -Name $cmd -ErrorAction Stop
}
if ($before -cne $env:PSModulePath) { throw 'PSModulePath was modified' }
$source = Join-Path $Scratch 'probe.txt'
$archive = Join-Path $Scratch 'probe.zip'
$dest = Join-Path $Scratch 'unpacked'
$hash = (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
Compress-Archive -LiteralPath $source -DestinationPath $archive
Expand-Archive -LiteralPath $archive -DestinationPath $dest
if ((Get-FileHash -LiteralPath (Join-Path $dest 'probe.txt') -Algorithm SHA256).Hash -ne $hash) {
    throw 'ZIP round trip mismatch'
}
Write-Output "$($PSVersionTable.PSVersion) $hash"
