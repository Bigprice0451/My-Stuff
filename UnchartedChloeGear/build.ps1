param([string]$Compiler = 'x86_64-w64-mingw32-clang++', [switch]$CompileOnly)
$ErrorActionPreference = 'Stop'
$buildDirectory = Join-Path $PSScriptRoot 'build'
$minhook = Join-Path $PSScriptRoot 'third_party\minhook-1.3.4'
$reshadeHeaders = Join-Path $PSScriptRoot '..\UnchartedPhotoModeFix\third_party\reshade\include'
New-Item -ItemType Directory -Path $buildDirectory -Force | Out-Null
if (-not $CompileOnly) {
$test = Join-Path $buildDirectory 'gear_policy_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -static "$PSScriptRoot\tests\gear_policy_tests.cpp" -o $test
if ($LASTEXITCODE -ne 0) { throw 'Policy test compilation failed' }
& $test
if ($LASTEXITCODE -ne 0) { throw 'Policy tests failed' }
& python -B (Join-Path $PSScriptRoot '..\UnchartedPhotoModeFix\tests\run_photo_studio_navigation_tests.py') --compiler $Compiler --equipment
if ($LASTEXITCODE -ne 0) { throw 'Equipment controls checks failed' }
}
$objects = @()
foreach ($source in @('buffer.c','hook.c','trampoline.c','hde\hde64.c')) {
    $object = Join-Path $buildDirectory (([IO.Path]::GetFileNameWithoutExtension($source)) + '.o')
    & $Compiler -x c -std=c11 -O2 -I "$minhook\include" -c "$minhook\src\$source" -o $object
    if ($LASTEXITCODE -ne 0) { throw "MinHook compilation failed: $source" }
    $objects += $object
}
$output = Join-Path $buildDirectory 'UnchartedChloeGear.addon64'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -shared -static '-Wl,--strip-all' "-Wl,-Map,$buildDirectory\UnchartedChloeGear.map" -isystem $reshadeHeaders -isystem "$minhook\include" "$PSScriptRoot\src\dllmain.cpp" @objects -lbcrypt -o $output
if ($LASTEXITCODE -ne 0) { throw 'Add-on compilation failed' }
Get-FileHash -LiteralPath $output | Format-List
