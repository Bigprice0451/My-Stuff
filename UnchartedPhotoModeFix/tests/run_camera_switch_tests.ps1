param([string]$Compiler='x86_64-w64-mingw32-clang++',
    [string]$GameImage='Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe')
$ErrorActionPreference='Stop'
if((Get-FileHash -LiteralPath $GameImage -Algorithm SHA256).Hash -ne 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A'){throw 'Unsupported camera fixture image'}
& python -B (Join-Path $PSScriptRoot 'run_photo_studio_navigation_tests.py') --camera-switch --compiler $Compiler
if($LASTEXITCODE -ne 0){throw 'Camera shortcut controls failed'}
$output=Join-Path $PSScriptRoot '..\build\exploration_camera_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'exploration_camera_tests.cpp') -o $output
if($LASTEXITCODE -ne 0){throw 'Exploration fixture did not compile'}
& $output $GameImage
if($LASTEXITCODE -ne 0){throw 'Exploration camera guards failed'}
