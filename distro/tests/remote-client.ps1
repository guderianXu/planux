# Exercise the same reconnect policy as the Windows shortcut, without an account.
$ErrorActionPreference='Stop'
$path=Join-Path $PSScriptRoot '../package/planux-remote-desktop/connect.ps1'
$errors=$null
$tree=[System.Management.Automation.Language.Parser]::ParseFile($path,[ref]$null,[ref]$errors)
if ($errors) { throw $errors[0] }
$policy=$tree.Find({param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and
    $n.Name -eq 'Get-PlanuxRetryDelay'},$false)
if (!$policy) { throw 'No bounded retry for a protocol disconnect' }
. ([scriptblock]::Create($policy.Extent.Text))
if ((Get-PlanuxRetryDelay 3334 0 $true $false) -le 0) {throw 'First protocol failure dropped'}
if ((Get-PlanuxRetryDelay 3334 1 $true $false) -le (Get-PlanuxRetryDelay 3334 0 $true $false)) {
    throw 'Reconnect did not back off'
}
if ((Get-PlanuxRetryDelay 3334 2 $true $false) -or (Get-PlanuxRetryDelay 3334 0 $true $true) -or
    (Get-PlanuxRetryDelay 3334 0 $false $false)) { throw 'Unexpected retry on check, login or exhausted budget' }
foreach ($reason in 0,1,2,3,263,2055,2308,8199) {
    if (Get-PlanuxRetryDelay $reason 0 $true $false) {throw "Unexpected retry for $reason"}
}
Write-Output 'Windows RDP bounded protocol reconnect policy passed'
