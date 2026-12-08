param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
& python -B (Join-Path $PSScriptRoot 'test_native_expression_selector.py')
if ($LASTEXITCODE -ne 0) { throw 'Original native expression selector/application checks failed' }
$testDirectory=Join-Path ([System.IO.Path]::GetTempPath()) ('native-expression-tests-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testDirectory | Out-Null
try {
    $scopeOutput=Join-Path $testDirectory 'native_photo_callback_tests.exe'
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'native_photo_callback_tests.cpp') -o $scopeOutput
    if ($LASTEXITCODE -ne 0) { throw 'Native Photo callback scope fixture compilation failed' }
    & $scopeOutput
    if ($LASTEXITCODE -ne 0) { throw 'Native Photo callback scope lifecycle checks failed' }
    $output=Join-Path $testDirectory 'native_expression_selector_tests.exe'
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'native_expression_selector_tests.cpp') -o $output
    if ($LASTEXITCODE -ne 0) { throw 'Native expression selector fixture compilation failed' }
    & $output
    if ($LASTEXITCODE -ne 0) { throw 'Native expression selector lifecycle checks failed' }
} finally {
    $resolved=[System.IO.Path]::GetFullPath($testDirectory)
    $tempRoot=[System.IO.Path]::GetFullPath([System.IO.Path]::GetTempPath()).TrimEnd('\')+'\'
    if (!$resolved.StartsWith($tempRoot,[System.StringComparison]::OrdinalIgnoreCase) -or
        !(Split-Path -Leaf $resolved).StartsWith('native-expression-tests-')) { throw 'Unexpected fixture cleanup path' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
