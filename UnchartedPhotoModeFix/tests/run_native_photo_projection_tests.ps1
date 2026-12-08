param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
& python -B (Join-Path $PSScriptRoot '..\..\PoseLibrary\test_native_projection.py')
if ($LASTEXITCODE -ne 0) { throw 'Original native projection fixture failed' }
$testDirectory=Join-Path ([System.IO.Path]::GetTempPath()) ('photo-projection-tests-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testDirectory | Out-Null
try {
    $output=Join-Path $testDirectory 'native_photo_projection_tests.exe'
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'native_photo_projection_tests.cpp') -o $output
    if ($LASTEXITCODE -ne 0) { throw 'Projection fixture compilation failed' }
    & $output
    if ($LASTEXITCODE -ne 0) { throw 'Projection fixtures failed' }
} finally {
    $resolved=[System.IO.Path]::GetFullPath($testDirectory)
    $tempRoot=[System.IO.Path]::GetFullPath([System.IO.Path]::GetTempPath()).TrimEnd('\')+'\'
    if (!$resolved.StartsWith($tempRoot,[System.StringComparison]::OrdinalIgnoreCase) -or
        !(Split-Path -Leaf $resolved).StartsWith('photo-projection-tests-')) { throw 'Unexpected fixture cleanup path' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
