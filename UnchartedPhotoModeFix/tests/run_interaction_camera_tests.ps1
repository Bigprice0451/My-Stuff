param([string]$Compiler = 'x86_64-w64-mingw32-clang++',
    [string]$GameImage = 'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe')
$ErrorActionPreference = 'Stop'
if ((Get-FileHash -LiteralPath $GameImage -Algorithm SHA256).Hash -ne 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A') { throw 'Unsupported interaction camera fixture image' }
$interactionRoot = Split-Path -Parent $PSScriptRoot
$interactionOutput = Join-Path $interactionRoot 'build\interaction_camera_tests.exe'
$interactionInclude = Join-Path $interactionRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $interactionOutput) | Out-Null
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $interactionInclude (Join-Path $PSScriptRoot 'interaction_camera_tests.cpp') -o $interactionOutput
if ($LASTEXITCODE -ne 0) { throw 'Interaction camera compilation failed' }
foreach ($interactionScenario in @('normal','bad-layout','bad-animated','hook-failure','retired-inspection-layout')) {
    & $interactionOutput $interactionScenario $GameImage
    if ($LASTEXITCODE -ne 0) { throw "Interaction scenario failed: $interactionScenario" }
}
$interactionObjects=@(& (Join-Path $interactionRoot 'Build-NativeDependencies.ps1') -Compiler $Compiler)
$interactionRelay=Join-Path $interactionRoot 'build\interaction_camera_relay_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -DINTERACTION_REAL_RELAY -I $interactionInclude `
    (Join-Path $PSScriptRoot 'interaction_camera_tests.cpp') @interactionObjects -o $interactionRelay
if($LASTEXITCODE -ne 0){throw 'Real interaction relay compilation failed'}
& $interactionRelay normal $GameImage
if($LASTEXITCODE -ne 0){throw 'Real interaction relay test failed'}
