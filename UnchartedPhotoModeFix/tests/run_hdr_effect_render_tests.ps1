param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$hdrRoot=Split-Path -Parent $PSScriptRoot
$hdrOutput=Join-Path $hdrRoot 'build\hdr_effect_render_tests'
New-Item -ItemType Directory -Force -Path $hdrOutput | Out-Null
& (Join-Path $hdrRoot 'Build-HdrEffect.ps1') -Compiler $Compiler
& (Join-Path $hdrRoot 'build\compile_hdr_effect.exe') (Join-Path $hdrRoot 'src\shaders\ChloeHDR.fx') --emit-directory $hdrOutput
if($LASTEXITCODE -ne 0){throw 'Could not emit actual FX test bytecode'}
$hdrTest=Join-Path $hdrOutput 'hdr_effect_render_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'hdr_effect_render_tests.cpp') -ld3d11 -ldxgi -o $hdrTest
if($LASTEXITCODE -ne 0){throw 'HDR rendering fixture compilation failed'}
& $hdrTest $hdrOutput
if($LASTEXITCODE -ne 0){throw 'Actual HDR effect rendering failed'}
