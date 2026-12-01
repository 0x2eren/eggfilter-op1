# install.ps1 - imports the test signing cert and installs EggFilter.
# Run elevated, from the folder containing EggFilter.inf.
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

$principal = [Security.Principal.WindowsPrincipal] [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "Run this script as Administrator."
}

$cer = Join-Path $here "EggFilter.cer"
if (Test-Path $cer) {
    Write-Host "Importing test certificate..."
    Import-Certificate -FilePath $cer -CertStoreLocation "Cert:\LocalMachine\Root"             | Out-Null
    Import-Certificate -FilePath $cer -CertStoreLocation "Cert:\LocalMachine\TrustedPublisher" | Out-Null
}

$inf = Join-Path $here "EggFilter.inf"
Write-Host "Installing driver package..."
pnputil /add-driver $inf /install

Write-Host ""
Write-Host "Now UNPLUG and REPLUG the OP1 8K so the upper filter binds."
Write-Host "Then run EggEngine.exe from this folder."
