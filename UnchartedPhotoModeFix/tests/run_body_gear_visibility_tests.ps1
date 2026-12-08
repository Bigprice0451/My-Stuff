param([string]$Compiler = 'x86_64-w64-mingw32-clang++',
    [string]$GameImage = 'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe')
$ErrorActionPreference = 'Stop'
if ((Get-FileHash -LiteralPath $GameImage -Algorithm SHA256).Hash -ne 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A') { throw 'Unsupported visibility consumer fixture source image' }
$output = Join-Path $PSScriptRoot '..\build\body_gear_visibility_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'body_gear_visibility_tests.cpp') -o $output
if ($LASTEXITCODE -ne 0) { throw 'Body equipment test compilation failed' }
& $output $GameImage
if ($LASTEXITCODE -ne 0) { throw 'Body equipment tests failed' }
