param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$photoRoot=Split-Path -Parent $PSScriptRoot
$photoOutput=Join-Path $photoRoot 'build'
$photoInclude=Join-Path $photoRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
$photoObjects=@(& (Join-Path $photoRoot 'Build-NativeDependencies.ps1') -Compiler $Compiler)
foreach($photoTest in @('native_photo_options_tests','native_photo_render_tests')) {
    $photoBinary=Join-Path $photoOutput ($photoTest+'.exe')
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $photoInclude `
        (Join-Path $PSScriptRoot ($photoTest+'.cpp')) @photoObjects -o $photoBinary
    if($LASTEXITCODE -ne 0){throw "$photoTest compilation failed"}
    & $photoBinary
    if($LASTEXITCODE -ne 0){throw "$photoTest failed"}
}
$recenterBinary=Join-Path $photoOutput 'camera_recenter_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $photoInclude `
    (Join-Path $PSScriptRoot 'camera_recenter_tests.cpp') (Join-Path $PSScriptRoot 'camera_recenter_fixture.S') `
    (Join-Path $photoRoot 'src\native_camera_recenter_hook.S') @photoObjects -o $recenterBinary
if($LASTEXITCODE -ne 0){throw 'Camera recentering fixture compilation failed'}
& $recenterBinary
if($LASTEXITCODE -ne 0){throw 'Camera recentering fixture failed'}
