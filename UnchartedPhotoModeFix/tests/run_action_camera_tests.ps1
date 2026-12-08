param([string]$Compiler = 'x86_64-w64-mingw32-clang++',
    [string]$GameImage = 'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe')
$ErrorActionPreference = 'Stop'
if ((Get-FileHash -LiteralPath $GameImage -Algorithm SHA256).Hash -ne 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A') { throw 'Unsupported camera fixture source image' }
$cameraRoot = Split-Path -Parent $PSScriptRoot
$cameraOutput = Join-Path $cameraRoot 'build\action_camera_tests.exe'
$cameraIncludes = Join-Path $cameraRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $cameraOutput) | Out-Null
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I $cameraIncludes (Join-Path $PSScriptRoot 'action_camera_tests.cpp') `
    (Join-Path $cameraRoot 'src\native_ledge_damp_hook.S') -o $cameraOutput
if ($LASTEXITCODE -ne 0) { throw 'Camera adapter test compilation failed' }
foreach ($cameraScenario in @('normal','bad-signature','bad-vtable','bad-damp-signature','create-failure','enable-failure','settling-create-failure','settling-enable-failure')) {
    & $cameraOutput $cameraScenario $GameImage
    if ($LASTEXITCODE -ne 0) { throw "Camera adapter scenario failed: $cameraScenario" }
}
& (Join-Path $PSScriptRoot 'run_ledge_damp_hook_tests.ps1') -Compiler $Compiler -GameImage $GameImage
