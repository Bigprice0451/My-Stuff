param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
$project=Split-Path -Parent $PSScriptRoot
$output=Join-Path $project 'build\hand_pose_tests.exe'
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $output) | Out-Null
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'hand_pose_tests.cpp') -lbcrypt -o $output
if($LASTEXITCODE -ne 0){throw 'Hand-pose checks did not compile'}
& $output
if($LASTEXITCODE -ne 0){throw 'Hand-pose checks failed'}
$workflow=Join-Path $project 'build\hand_pose_workflow_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static (Join-Path $PSScriptRoot 'hand_pose_workflow_tests.cpp') -lbcrypt -o $workflow
if($LASTEXITCODE -ne 0){throw 'Hand workflow checks did not compile'}
& $workflow
if($LASTEXITCODE -ne 0){throw 'Hand workflow checks failed'}
