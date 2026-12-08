param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$clothRoot=Split-Path -Parent $PSScriptRoot
$clothBuild=Join-Path $clothRoot 'build'
$clothInclude=Join-Path $clothRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
python -B (Join-Path $PSScriptRoot 'test_cloth_native_transform.py')
if($LASTEXITCODE -ne 0) { throw 'Exact original cloth transform fixture failed.' }
python -B (Join-Path $PSScriptRoot 'test_native_cloth_inventory.py')
if($LASTEXITCODE -ne 0) { throw 'Exact original FgData allocation/traversal fixture failed.' }
python -B (Join-Path $PSScriptRoot 'prepare_native_cloth_hook_fixture.py')
if($LASTEXITCODE -ne 0) { throw 'Native cloth hook/callsite guards failed.' }
$clothObjects=@('buffer.o','hook.o','trampoline.o','hde64.o') | ForEach-Object {
    $clothObject=Join-Path $clothBuild "native_taa_tests\$_"
    if(!(Test-Path -LiteralPath $clothObject)) { throw 'Run native TAA tests first to build the existing guarded MinHook objects.' }
    $clothObject
}
foreach($clothTest in @('cloth_pose_capture','cloth_pose_math','cloth_pose_followers','native_cloth_stepper','native_cloth_seek','accessory_pose','native_accessory_lock')) {
    $clothExe=Join-Path $clothBuild "${clothTest}_tests.exe"
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $clothInclude `
        (Join-Path $PSScriptRoot "${clothTest}_tests.cpp") @clothObjects -o $clothExe
    if($LASTEXITCODE -ne 0) { throw "Cloth test compilation failed: $clothTest" }
    & $clothExe
    if($LASTEXITCODE -ne 0) { throw "Cloth isolated test failed: $clothTest" }
}

# Keep the large retained matrix cache off native-thread stacks. A whole-state
# aggregate reset previously made Clang emit a 42 KB temporary in these methods.
$clothStackObject=Join-Path $clothBuild 'native_cloth_seek_stack.o'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -fstack-usage -c -I $clothInclude `
    (Join-Path $PSScriptRoot 'native_cloth_seek_tests.cpp') -o $clothStackObject
if($LASTEXITCODE -ne 0) { throw 'Native cloth stack audit compilation failed.' }
$clothStackUsage=Get-Content -LiteralPath ([IO.Path]::ChangeExtension($clothStackObject,'.su'))
$clothStackMethods=@('15arm_native_seek','11synchronize','18finish_native_seek','18native_seek_status')
foreach($clothMethod in $clothStackMethods) {
    $clothMatches=@($clothStackUsage | Where-Object { $_ -match (':_ZN10cloth_pose7Runtime'+$clothMethod+'[^\t]*\t') })
    if($clothMatches.Count -ne 1) { throw "Missing or ambiguous native cloth stack record: $clothMethod" }
    $clothColumns=$clothMatches[0] -split "`t"
    if($clothColumns[2] -ne 'static' -or [int]$clothColumns[1] -gt 1024) {
        throw "Native cloth lifecycle method exceeds its 1 KB static stack budget: $clothMethod"
    }
}
Write-Output 'Native cloth lifecycle stack budget: PASS (4 optimized methods).'
