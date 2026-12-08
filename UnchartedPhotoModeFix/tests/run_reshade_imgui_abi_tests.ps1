param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
# Discover by-value vector APIs from the pinned host table. New panels must
# cross the same ABI bridge; checking only its old callers missed the tongue UI.
$overlay = Get-Content -LiteralPath (Join-Path $project 'third_party\reshade\include\reshade_overlay.hpp') -Raw
$vectorApis = [regex]::Matches($overlay, 'ImVec[24]\s*\(\*(\w+)\)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
if (-not ($vectorApis -contains 'GetContentRegionAvail')) { throw 'Could not identify the pinned vector API table' }
$unsafeCall = '\bImGui::(' + (($vectorApis | ForEach-Object { [regex]::Escape($_) }) -join '|') + ')\s*\('
foreach ($source in Get-ChildItem -LiteralPath (Join-Path $project 'src') -File) {
    if ($source.Extension -notin '.hpp','.cpp') { continue }
    if ([regex]::IsMatch([IO.File]::ReadAllText($source.FullName), $unsafeCall)) {
        throw "Direct by-value ReShade vector call in $($source.Name); use reshade_imgui_abi"
    }
}
$build = Join-Path $project 'build\reshade_imgui_abi'
New-Item -ItemType Directory -Path $build -Force | Out-Null
$fixtureObject = Join-Path $build 'msvc_fixture.obj'
$fixtureDll = Join-Path $build 'msvc_fixture.dll'
$linker = Join-Path (Split-Path (Get-Command $Compiler).Source -Parent) 'ld.lld.exe'
& $Compiler --target=x86_64-pc-windows-msvc -std=c++20 -O2 -Wall -Wextra -Werror -c `
    (Join-Path $PSScriptRoot 'reshade_imgui_msvc_fixture.cpp') -o $fixtureObject
if ($LASTEXITCODE -ne 0) { throw 'MSVC ABI fixture compilation failed' }
& $linker -flavor link /dll /noentry /nodefaultlib $fixtureObject "/out:$fixtureDll"
if ($LASTEXITCODE -ne 0) { throw 'MSVC ABI fixture link failed' }
$test = Join-Path $build 'reshade_imgui_abi_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static -municode `
    -isystem (Join-Path $project 'third_party\reshade\include') `
    (Join-Path $PSScriptRoot 'reshade_imgui_abi_tests.cpp') -o $test
if ($LASTEXITCODE -ne 0) { throw 'MinGW ABI test compilation failed' }
& $test $fixtureDll
if ($LASTEXITCODE -ne 0) { throw 'Cross-compiler ImGui ABI test failed' }
