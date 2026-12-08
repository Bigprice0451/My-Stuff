param(
    [string]$Compiler = 'x86_64-w64-mingw32-clang++',
    [string]$OutputDirectory = "$PSScriptRoot\build\native_taa_tests"
)
$ErrorActionPreference = 'Stop'
$minHook = Join-Path $PSScriptRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4'
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$trampoline = Join-Path $OutputDirectory 'trampoline.c'
python -B (Join-Path $PSScriptRoot 'prepare_native_taa_minhook.py') `
    (Join-Path $minHook 'src\trampoline.c') $trampoline | Write-Host
if ($LASTEXITCODE -ne 0) { throw 'Guarded MinHook compatibility preparation failed' }
$sources = @(
    (Join-Path $minHook 'src\buffer.c'),
    (Join-Path $minHook 'src\hook.c'),
    $trampoline,
    (Join-Path $minHook 'src\hde\hde64.c')
)
foreach ($source in $sources) {
    $object = Join-Path $OutputDirectory (([IO.Path]::GetFileNameWithoutExtension($source)) + '.o')
    & $Compiler -x c -std=c11 -O2 -I "$minHook\include" -I "$minHook\src" -c $source -o $object
    if ($LASTEXITCODE -ne 0) { throw "Native dependency compilation failed: $source" }
    $object
}
