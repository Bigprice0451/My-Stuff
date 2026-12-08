param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
& python -B (Join-Path $PSScriptRoot 'test_native_sun.py')
if ($LASTEXITCODE -ne 0) { throw 'Original native sun guard/math/setter fixtures failed' }
$testDirectory=Join-Path ([System.IO.Path]::GetTempPath()) ('photo-sun-tests-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testDirectory | Out-Null
try {
    $output=Join-Path $testDirectory 'native_sun_runtime_tests.exe'
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'native_sun_runtime_tests.cpp') -o $output
    if ($LASTEXITCODE -ne 0) { throw 'Native sun fixture compilation failed' }
    & $output
    if ($LASTEXITCODE -ne 0) { throw 'Native sun runtime fixtures failed' }
} finally {
    $resolved=[System.IO.Path]::GetFullPath($testDirectory)
    $tempRoot=[System.IO.Path]::GetFullPath([System.IO.Path]::GetTempPath()).TrimEnd('\')+'\'
    if (!$resolved.StartsWith($tempRoot,[System.StringComparison]::OrdinalIgnoreCase) -or
        !(Split-Path -Leaf $resolved).StartsWith('photo-sun-tests-')) { throw 'Unexpected fixture cleanup path' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
