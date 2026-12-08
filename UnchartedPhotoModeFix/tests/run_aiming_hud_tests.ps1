param([string]$Compiler = 'x86_64-w64-mingw32-clang++',
      [string]$GameDirectory = 'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection')
$ErrorActionPreference = 'Stop'
$hudTestOutput = Join-Path (Split-Path -Parent $PSScriptRoot) 'build\aiming_hud_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'aiming_hud_tests.cpp') -o $hudTestOutput
if ($LASTEXITCODE -ne 0) { throw 'Aiming HUD tests did not compile' }
& $hudTestOutput
if ($LASTEXITCODE -ne 0) { throw 'Aiming HUD tests failed' }
$hudGame = $GameDirectory
if ((Get-FileHash -LiteralPath (Join-Path $hudGame 'tll.exe')).Hash -ne 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A') { throw 'Unsupported HUD fixture image' }
$hudInclude = Join-Path (Split-Path -Parent $PSScriptRoot) '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
$hudInstallOutput = Join-Path (Split-Path -Parent $PSScriptRoot) 'build\aiming_hud_install_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $hudInclude (Join-Path $PSScriptRoot 'aiming_hud_install_tests.cpp') -o $hudInstallOutput
if ($LASTEXITCODE -ne 0) { throw 'Aiming HUD installation tests did not compile' }
foreach ($hudScenario in @('normal','bad-signature','bad-import','create-failure','enable-failure')) {
    & $hudInstallOutput $hudScenario (Join-Path $hudGame 'tll.exe') (Join-Path $hudGame 'iggy_w64_final.dll')
    if ($LASTEXITCODE -ne 0) { throw "Aiming HUD installation scenario failed: $hudScenario" }
}
