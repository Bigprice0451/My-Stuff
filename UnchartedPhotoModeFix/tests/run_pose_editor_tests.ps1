param([string]$Compiler = 'x86_64-w64-mingw32-clang++')
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
& python -B (Join-Path $project '..\PoseLibrary\export_pose_editor_rig.py') --check
if ($LASTEXITCODE -ne 0) { throw 'Pose editor native rig metadata check failed' }
$output = Join-Path $project 'build\pose_editor_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'pose_editor_tests.cpp') -I (Join-Path $project 'src') -lbcrypt -o $output
if ($LASTEXITCODE -ne 0) { throw 'Pose editor test compilation failed' }
& $output
if ($LASTEXITCODE -ne 0) { throw 'Pose editor isolated tests failed' }
$cameraOutput = Join-Path $project 'build\pose_editor_camera_input_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'pose_editor_camera_input_tests.cpp') -o $cameraOutput
if ($LASTEXITCODE -ne 0) { throw 'Pose editor camera input test compilation failed' }
& $cameraOutput
if ($LASTEXITCODE -ne 0) { throw 'Pose editor camera input tests failed' }

$env:PYTHONPATH=Join-Path $project '..\analysis-libs'
& python -B (Join-Path $project '..\PoseLibrary\export_pose_editor_surface.py') --check
if ($LASTEXITCODE -ne 0) { throw 'Original Chloe visibility surface verification failed' }
& python -B (Join-Path $PSScriptRoot 'prepare_pose_visibility_fixture.py')
if ($LASTEXITCODE -ne 0) { throw 'Native surface visibility fixture generation failed' }
$visibilityOutput=Join-Path $project 'build\pose_editor_visibility_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'pose_editor_visibility_tests.cpp') -o $visibilityOutput
if ($LASTEXITCODE -ne 0) { throw 'Visibility test compilation failed' }
& $visibilityOutput (Join-Path $PSScriptRoot 'fixtures\pose_visibility_native.bin')
if ($LASTEXITCODE -ne 0) { throw 'Surface visibility and overlap tests failed' }
