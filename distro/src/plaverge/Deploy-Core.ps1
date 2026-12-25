# Run against a staged Windows Qt deployment, never a running installation.
param(
    [Parameter(Mandatory)][string]$Deployment,
    [Parameter(Mandatory)][string]$MihomoSource
)
$ErrorActionPreference = 'Stop'
$Deployment = (Resolve-Path -LiteralPath $Deployment).Path
$app = Join-Path $Deployment 'PlaVerge.exe'
if (!(Test-Path -LiteralPath $app -PathType Leaf)) { throw 'Stage PlaVerge.exe and its Qt dependencies first.' }
$info = (Get-Item -LiteralPath $app).VersionInfo
if ($info.ProductName -cne 'PlaVerge' -or $info.FileDescription -cne 'PlaVerge' -or $info.OriginalFilename -cne 'PlaVerge.exe') {
    throw 'Unexpected PlaVerge executable metadata.'
}
if (!(Test-Path -LiteralPath (Join-Path $Deployment 'platforms/qoffscreen.dll') -PathType Leaf)) {
    throw 'Include platforms/qoffscreen.dll from the same Qt build for the isolated tests.'
}
$files = 'verge-mihomo.exe','resources\geoip.dat','resources\geosite.dat','resources\Country.mmdb','resources\ASN.mmdb'
New-Item -ItemType Directory -Force -Path (Join-Path $Deployment 'resources') | Out-Null
foreach ($file in $files) {
    $src = Join-Path $MihomoSource $file
    $dst = Join-Path $Deployment $file
    $hash = (Get-FileHash -LiteralPath $src).Hash
    if (!(Test-Path -LiteralPath $dst)) { [IO.File]::Copy((Resolve-Path -LiteralPath $src).Path,$dst) }
    if ((Get-FileHash -LiteralPath $dst).Hash -ne $hash) { throw "Different $file in target; use a fresh directory." }
}
$platform = $env:QT_QPA_PLATFORM
$backend = $env:QT_QUICK_BACKEND
$instance = $env:PLAVERGE_TEST_INSTANCE
try {
    $env:QT_QPA_PLATFORM = 'offscreen'
    $env:QT_QUICK_BACKEND = 'software'
    $env:PLAVERGE_TEST_INSTANCE = Get-Random -Minimum 10000000 -Maximum 99999999
    foreach ($test in '--self-test','--check-migration','--check-activation','--check-core') {
        $proc = Start-Process -WindowStyle Hidden -FilePath $app -WorkingDirectory $Deployment -ArgumentList $test -Wait -PassThru
        if ($proc.ExitCode -ne 0) { throw "$test failed: $($proc.ExitCode)" }
        Write-Host "$test passed"
    }
} finally {
    $env:QT_QPA_PLATFORM = $platform
    $env:QT_QUICK_BACKEND = $backend
    $env:PLAVERGE_TEST_INSTANCE = $instance
}
