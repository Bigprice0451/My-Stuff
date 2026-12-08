param(
    [string]$Compiler = 'x86_64-w64-mingw32-clang++',
    [string]$PreviewSeal = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'preview-bundles')
)
$ErrorActionPreference='Stop'
$project=Split-Path $PSScriptRoot -Parent
$test=Join-Path $project 'build\pose_preview_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -municode `
    (Join-Path $PSScriptRoot 'pose_preview_tests.cpp') -lole32 -lwindowscodecs -luuid -o $test
if ($LASTEXITCODE -ne 0) { throw 'Pose preview compilation failed' }
$bundle=Join-Path $PreviewSeal 'body'
$expressions=$PreviewSeal
if(-not (Test-Path -LiteralPath $bundle) -or -not (Test-Path -LiteralPath (Join-Path $expressions 'expression'))){
    throw 'PreviewSeal must contain the immutable body and expression preview bundles.'
}
& $test $bundle $expressions
if ($LASTEXITCODE -ne 0) { throw 'Pose preview checks failed' }
$hdrTest=Join-Path $project 'build\pose_preview_hdr_tests.exe'
$shaderPins=@{
    'imgui_ps_4_0.hlsl'='805C580DA0509571453BFCF6BC69E6434FABAC8BC4F7B2C4639A87FBCE43DB15'
    'imgui_hdr.hlsl'='0A67303CA1B6A05BB312E03514088AE986C2F907E4E9379FAD7003D0864E4045'
}
foreach($name in $shaderPins.Keys){
    if((Get-FileHash -LiteralPath (Join-Path $project ('third_party\reshade\res\shaders\'+$name))).Hash -ne $shaderPins[$name]){
        throw "The original ReShade GUI shader changed: $name"
    }
}
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -municode `
    (Join-Path $PSScriptRoot 'pose_preview_hdr_tests.cpp') -ld3d11 -ld3dcompiler -o $hdrTest
if ($LASTEXITCODE -ne 0) { throw 'HDR preview compilation failed' }
& $hdrTest (Join-Path $project 'third_party\reshade\res\shaders\imgui_ps_4_0.hlsl')
if ($LASTEXITCODE -ne 0) { throw 'HDR preview shader validation failed' }
