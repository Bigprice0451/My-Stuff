param([string]$Compiler='x86_64-w64-mingw32-clang++',
    [string]$GameImage='Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe')
$ErrorActionPreference='Stop'
if((Get-FileHash -LiteralPath $GameImage).Hash -ne 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A'){throw 'Unsupported native fixture image'}
$photo=Split-Path -Parent $PSScriptRoot
$objects=@(& (Join-Path $photo 'Build-NativeDependencies.ps1') -Compiler $Compiler)
$binary=Join-Path $photo 'build\ledge_damp_hook_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I (Join-Path $photo '..\UnchartedChloeGear\third_party\minhook-1.3.4\include') `
    (Join-Path $PSScriptRoot 'ledge_damp_hook_tests.cpp') (Join-Path $photo 'src\native_ledge_damp_hook.S') @objects -o $binary
if($LASTEXITCODE){throw 'Real camera hook fixture compilation failed'}
& $binary $GameImage
if($LASTEXITCODE){throw 'Real camera hook installation/ABI test failed'}
