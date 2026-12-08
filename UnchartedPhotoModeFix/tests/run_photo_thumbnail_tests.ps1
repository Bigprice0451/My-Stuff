param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$build = Join-Path $project 'build'
New-Item -ItemType Directory -Path $build -Force | Out-Null
$test=Join-Path $build 'photo_thumbnail_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'photo_thumbnail_tests.cpp') -lole32 -lwindowscodecs -luuid -o $test
if ($LASTEXITCODE -ne 0) { throw 'Photo thumbnail compilation failed' }
Push-Location $build
try { & $test; if ($LASTEXITCODE -ne 0) { throw 'Photo thumbnail tests failed' } }
finally { Pop-Location }
# The old backbuffer-by-value call crashes across MSVC/MinGW before readback.
# Enforce the stable native DXGI output-pointer path in every production file.
foreach ($source in Get-ChildItem -LiteralPath (Join-Path $project 'src') -File) {
    if ($source.Extension -in '.hpp','.cpp' -and [regex]::IsMatch([IO.File]::ReadAllText($source.FullName),
        '(?:\.|->)\s*(get_back_buffer|get_current_back_buffer|get_resource_desc|get_resource_from_view)\s*\(')) {
        throw "Unsafe ReShade aggregate return in $($source.Name); validate its cross-compiler ABI before adding the call."
    }
}
$runtimeTest=Join-Path $build 'photo_thumbnail_runtime_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -isystem (Join-Path $project 'third_party\reshade\include') `
    (Join-Path $PSScriptRoot 'photo_thumbnail_runtime_tests.cpp') -ld3d11 -ldxgi -luser32 -o $runtimeTest
if ($LASTEXITCODE -ne 0) { throw 'Photo thumbnail native adapter compilation failed' }
& $runtimeTest
if ($LASTEXITCODE -ne 0) { throw 'Photo thumbnail native adapter failed' }
$cameraTest=Join-Path $build 'thumbnail_camera_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'thumbnail_camera_tests.cpp') -lbcrypt -lole32 -lwindowscodecs -luuid -o $cameraTest
if ($LASTEXITCODE -ne 0) { throw 'Thumbnail camera compilation failed' }
& $cameraTest
if ($LASTEXITCODE -ne 0) { throw 'Thumbnail camera tests failed' }
