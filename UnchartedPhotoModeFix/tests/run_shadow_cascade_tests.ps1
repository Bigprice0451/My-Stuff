param([Parameter(Mandatory=$true)][string]$Compiler,
      [Parameter(Mandatory=$true)][string]$Capture,
      [Parameter(Mandatory=$true)][string]$ReShade,
      [Parameter(Mandatory=$true)][string]$TestRoot)
$ErrorActionPreference='Stop'
if(Test-Path -LiteralPath $TestRoot){throw 'Use a new isolated TestRoot'}
$root=Split-Path -Parent $PSScriptRoot
New-Item -ItemType Directory -Path $TestRoot | Out-Null
Copy-Item -LiteralPath $ReShade -Destination (Join-Path $TestRoot 'dxgi.dll')
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -shared `
    -isystem (Join-Path $root 'third_party\reshade\include') (Join-Path $PSScriptRoot 'shadow_cascade_live_fixture.cpp') `
    -lbcrypt -o (Join-Path $TestRoot 'ShadowFixture.addon64')
if($LASTEXITCODE -ne 0){throw 'Fixture add-on compilation failed'}
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'shadow_cascade_reshade_host.cpp') -ld3d12 -ldxgi -o (Join-Path $TestRoot 'host.exe')
if($LASTEXITCODE -ne 0){throw 'Fixture host compilation failed'}
Push-Location -LiteralPath $TestRoot
try {& '.\host.exe' $Capture;if($LASTEXITCODE -ne 0){throw 'ReShade cascade fixture failed'}}
finally {Pop-Location}
