param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
& python -B (Join-Path $PSScriptRoot 'test_native_photo_camera.py')
if ($LASTEXITCODE -ne 0) { throw 'Exact native camera source guards failed' }
$testDirectory=Join-Path ([System.IO.Path]::GetTempPath()) ('photo-camera-tests-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testDirectory | Out-Null
try {
    $output=Join-Path $testDirectory 'native_photo_camera_tests.exe'
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'native_photo_camera_tests.cpp') -o $output
    if ($LASTEXITCODE -ne 0) { throw 'Native camera fixture compilation failed' }
    & $output
    if ($LASTEXITCODE -ne 0) { throw 'Native camera fixtures failed' }
} finally {
    # Delete only the uniquely created test directory, after checking its parent.
    $resolved=[System.IO.Path]::GetFullPath($testDirectory)
    $tempRoot=[System.IO.Path]::GetFullPath([System.IO.Path]::GetTempPath()).TrimEnd('\')+'\'
    if (!$resolved.StartsWith($tempRoot,[System.StringComparison]::OrdinalIgnoreCase) -or
        !(Split-Path -Leaf $resolved).StartsWith('photo-camera-tests-')) { throw 'Unexpected fixture cleanup path' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
