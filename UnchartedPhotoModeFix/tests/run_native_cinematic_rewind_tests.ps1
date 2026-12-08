param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$testDirectory=Join-Path ([IO.Path]::GetTempPath()) ('UnchartedCinematicClientTests-'+[guid]::NewGuid().ToString('N'))
[void](New-Item -ItemType Directory -Path $testDirectory)
try {
    $output=Join-Path $testDirectory 'native_cinematic_rewind_tests.exe'
    $hookHeaders=Join-Path $PSScriptRoot '..\..\UnchartedChloeGear\third_party\minhook-1.3.4\include'
    & $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -fstack-usage -I $hookHeaders (Join-Path $PSScriptRoot 'native_cinematic_rewind_tests.cpp') -o $output
    if($LASTEXITCODE -ne 0){throw 'Native cinematic client tests failed to compile.'}
    $stackReport=Join-Path $testDirectory 'native_cinematic_rewind_tests.su'
    if(!(Test-Path -LiteralPath $stackReport)){throw 'Compiler did not emit required native stack-usage evidence.'}
    foreach($line in Get-Content -LiteralPath $stackReport){
        $fields=$line -split "`t"
        if($fields[0] -match 'src[/\\]native_(cinematic_|process_context)'){
            if($fields.Count -ne 3 -or $fields[2] -ne 'static' -or [int]$fields[1] -gt 32768){
                throw ('Native adapter stack frame exceeds its audited 32KB limit: '+$line)
            }
        }
    }
    & $output
    if($LASTEXITCODE -ne 0){throw 'Native cinematic client tests failed.'}
} finally {
    $resolved=[IO.Path]::GetFullPath($testDirectory)
    $tempRoot=[IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    if(!$resolved.StartsWith($tempRoot,[StringComparison]::OrdinalIgnoreCase) -or
       !(Split-Path $resolved -Leaf).StartsWith('UnchartedCinematicClientTests-')){
        throw 'Refusing cleanup outside the uniquely owned temporary test directory.'
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
