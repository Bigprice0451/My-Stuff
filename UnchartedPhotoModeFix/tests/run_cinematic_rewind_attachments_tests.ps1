param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$project=Split-Path -Parent $PSScriptRoot
$build=Join-Path $project 'build'
$headers=Join-Path $project '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
$objects=@('buffer.o','hook.o','trampoline.o','hde64.o') | ForEach-Object {
    $object=Join-Path $build "native_taa_tests\$_"
    if(!(Test-Path -LiteralPath $object)){throw 'Run native TAA tests first for the existing guarded MinHook objects.'}
    $object
}
$output=Join-Path $build 'cinematic_rewind_attachments_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $headers `
    (Join-Path $PSScriptRoot 'cinematic_rewind_attachments_tests.cpp') @objects -o $output
if($LASTEXITCODE -ne 0){throw 'Cinematic rewind attachment composition failed to compile.'}
& $output
if($LASTEXITCODE -ne 0){throw 'Cinematic rewind attachment composition failed.'}
