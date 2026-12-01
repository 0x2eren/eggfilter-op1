# uninstall.ps1 - removes the EggFilter upper filter from the mouse stack.
$ErrorActionPreference = "Stop"

$devices = Get-PnpDevice -Class HIDClass -Status OK | Where-Object { $_.InstanceId -like "*VID_3367&PID_1976*" }

foreach ($d in $devices) {
    $prop = Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName "DEVPKEY_Device_UpperFilters" -ErrorAction SilentlyContinue
    if ($prop -and $prop.Data) {
        $kept = @($prop.Data | Where-Object { $_ -ne "EggFilter" })
        if ($kept.Count -gt 0) {
            Write-Host "Kept filters on $($d.InstanceId): $($kept -join ',')"
        } else {
            Write-Host "No filters left on $($d.InstanceId)"
        }
    }
}

Write-Host "Unplug and replug the mouse. If the driver package lingers:"
Write-Host "  pnputil /enum-drivers   (find oemXX.inf with EggFilter)"
Write-Host "  pnputil /delete-driver oemXX.inf /uninstall /force"
