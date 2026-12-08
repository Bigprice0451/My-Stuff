param(
    [Parameter(Mandatory=$true)][string]$Compiler,
    [Parameter(Mandatory=$true)][string]$Package,
    [Parameter(Mandatory=$true)][string]$TestRoot
)
$ErrorActionPreference='Stop'
$fixture=[IO.Path]::GetFullPath($TestRoot)
if(Test-Path -LiteralPath $fixture){throw 'TestRoot must be a new isolated directory'}
$packageRoot=(Resolve-Path -LiteralPath $Package).Path
New-Item -ItemType Directory -Path (Join-Path $fixture 'UnchartedChloeAddon\DLSS5\RTX40') -Force | Out-Null
foreach($name in @('dxgi.dll','UnchartedPhotoModeFix.addon64','UnchartedChloeGear.addon64','Install-DLSS5.ps1',
                   'UnchartedChloeAddon\DLSS5\manifest.json','UnchartedChloeAddon\DLSS5\renodx-dlss5.payload',
                   'UnchartedChloeAddon\DLSS5\RTX40\nvngx_dlssnr.dll')) {
    Copy-Item -LiteralPath (Join-Path $packageRoot $name) -Destination (Join-Path $fixture $name)
}
& (Join-Path $fixture 'Install-DLSS5.ps1') -GameDirectory $fixture -Gpu RTX40
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -shared -static `
    -isystem (Join-Path $PSScriptRoot '..\third_party\reshade\include') `
    (Join-Path $PSScriptRoot 'dlss5_live_fixture.cpp') -lbcrypt -o (Join-Path $fixture 'NRFixture.addon64')
if($LASTEXITCODE -ne 0){throw 'NR fixture compilation failed'}
& $Compiler -std=c++20 -O2 -static (Join-Path $PSScriptRoot 'release_runtime_host.cpp') `
    -ld3d12 -ldxgi -ldxguid -luser32 -o (Join-Path $fixture 'release_runtime_host.exe')
if($LASTEXITCODE -ne 0){throw 'Software host compilation failed'}
Push-Location -LiteralPath $fixture
try {& '.\release_runtime_host.exe';if($LASTEXITCODE -ne 0){throw "Software host failed: $LASTEXITCODE"}}
finally {Pop-Location}
$result=Get-Content -Raw -LiteralPath (Join-Path $fixture 'dlss5-fixture-result.json') | ConvertFrom-Json
if($result.checks -ne 50 -or $result.live_control -ne 'passed' -or $result.depth_resources -ne 'passed'){throw 'NR/depth checks failed'}
Write-Output 'PASS: 50 actual backend/control/depth-resource checks. No game or neural evaluation was run.'
