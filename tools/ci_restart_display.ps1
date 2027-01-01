# Restarts every display device of a CI machine, as an update of a display
# driver does, and gives Windows a moment to list them again. Only for the
# nightly windows-display-restart in ci.yml: on a PC in use the screens go
# dark and programs can lose their devices, so it refuses to run on any
# machine but GitHub's own, a self-hosted runner among them.

$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
    Write-Output 'ci_restart_display: only on a machine of GitHub'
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
