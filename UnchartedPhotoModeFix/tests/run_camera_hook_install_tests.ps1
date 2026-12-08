param([string]$Compiler='x86_64-w64-mingw32-clang++')
$ErrorActionPreference='Stop'
& python -B (Join-Path $PSScriptRoot 'test_camera_hook_install.py') --compiler $Compiler
if ($LASTEXITCODE -ne 0) { throw 'Actual camera startup transaction tests failed' }
