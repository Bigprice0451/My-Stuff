param([string]$Compiler = 'x86_64-w64-mingw32-clang++',
    [string]$GameImage = 'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe')
$ErrorActionPreference = 'Stop'
if ((Get-FileHash -LiteralPath $GameImage -Algorithm SHA256).Hash -ne 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A') { throw 'Unsupported model-detail fixture source image' }
$detailRoot = Split-Path -Parent $PSScriptRoot
$detailOutput = Join-Path $detailRoot 'build\chloe_model_detail_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I (Join-Path $detailRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include') `
    (Join-Path $PSScriptRoot 'chloe_model_detail_tests.cpp') -o $detailOutput
if ($LASTEXITCODE -ne 0) { throw 'Chloe detail test compilation failed' }
foreach ($detailScenario in @('normal','bad-signature','bad-visibility-signature','create-failure','enable-failure')) {
    & $detailOutput $detailScenario $GameImage
    if ($LASTEXITCODE -ne 0) { throw "Chloe detail scenario failed: $detailScenario" }
}
