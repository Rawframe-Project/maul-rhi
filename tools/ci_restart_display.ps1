# Restarts every display device of a CI machine, as an update of a display
# driver does, and gives Windows a moment to list them again. Only for the
# nightly windows-display-restart in ci.yml: on a PC in use the screens go
# dark and programs can lose their devices, so it refuses to run elsewhere.

$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true') {
    Write-Output 'ci_restart_display: only on a CI machine'
    exit 1
}
$displays = @(Get-PnpDevice -Class Display -Status OK)
if ($displays.Count -eq 0) {
    Write-Output 'ci_restart_display: no display device'
    exit 1
}
foreach ($display in $displays) {
    pnputil /restart-device $display.InstanceId
    if ($LASTEXITCODE -ne 0) {
        exit 1
    }
}
Start-Sleep -Seconds 3
