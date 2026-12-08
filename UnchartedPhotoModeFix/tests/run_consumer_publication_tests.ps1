param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$publicationRoot=Split-Path $PSScriptRoot -Parent
$publicationBuild=Join-Path $publicationRoot 'build'
New-Item -ItemType Directory -Path $publicationBuild -Force | Out-Null
$publicationInclude=Join-Path $publicationRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
$publicationObjects=@('buffer.o','hook.o','trampoline.o','hde64.o') | ForEach-Object {
    $publicationObject=Join-Path $publicationBuild "native_taa_tests\$_"
    if(!(Test-Path -LiteralPath $publicationObject)){throw 'Run run_native_taa_tests.ps1 first for the existing MinHook objects.'}
    $publicationObject
}
$publicationExe=Join-Path $publicationBuild 'consumer_publication_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -I $publicationInclude `
    (Join-Path $PSScriptRoot 'consumer_publication_tests.cpp') @publicationObjects -lbcrypt -o $publicationExe
if($LASTEXITCODE -ne 0){throw 'Consumer publication fixture compilation failed.'}
& $publicationExe
if($LASTEXITCODE -ne 0){throw 'Consumer publication fixture failed.'}
