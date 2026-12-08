param(
    [string]$Compiler = 'x86_64-w64-mingw32-clang++',
    [string]$ReShadeInclude = "$PSScriptRoot\third_party\reshade\include",
    [switch]$CompileOnly,
    [string]$RecoilPack,
    [string]$GenesisDefinition,
    [switch]$PerformanceCapture
)

$ErrorActionPreference = 'Stop'
$shadowSource=Join-Path $PSScriptRoot 'src\shaders\U4SunShadowBlend.hlsl'
$shadowHeader=Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'src\shadow_cascade_blend.generated.hpp')
$shadowSourceHash=(Get-FileHash -LiteralPath $shadowSource -Algorithm SHA256).Hash.ToLower()
if(-not $shadowHeader.Contains(('// Source SHA256: '+$shadowSourceHash))){throw 'Shadow shader source changed. Regenerate with tools/build_shadow_blend.py and run the cascade tests before building.'}
$source = Join-Path $PSScriptRoot 'src\dllmain.cpp'
$testSource = Join-Path $PSScriptRoot 'tests\free_camera_math_tests.cpp'
$outputDirectory = Join-Path $PSScriptRoot 'build'
$output = Join-Path $outputDirectory 'UnchartedPhotoModeFix.addon64'
$testOutput = Join-Path $outputDirectory 'free_camera_math_tests.exe'
$minHook = Join-Path $PSScriptRoot '..\UnchartedChloeGear\third_party\minhook-1.3.4'

if (-not (Test-Path -LiteralPath $source)) {
    throw "Missing source file: $source"
}
if (-not (Test-Path -LiteralPath $testSource)) {
    throw "Missing test source file: $testSource"
}
if (-not (Test-Path -LiteralPath (Join-Path $ReShadeInclude 'reshade.hpp'))) {
    throw "Missing ReShade API headers: $ReShadeInclude"
}
if (-not (Test-Path -LiteralPath $outputDirectory)) {
    New-Item -ItemType Directory -Path $outputDirectory | Out-Null
}

# The retired HDR highlight effect is intentionally absent from this release.
# HDR-aware thumbnail decoding remains part of Photo Studio itself.
$captureFlags = @()
if ($PerformanceCapture) { $captureFlags = @('-DPHOTO_STUDIO_PERFORMANCE_CAPTURE=1'); Write-Host 'Private timing probes available on recorder request; idle by default.' }

$rippleFlags = @()
if ($RecoilPack -or $GenesisDefinition) {
    if (!$RecoilPack -or !$GenesisDefinition) { throw 'Supply both -RecoilPack and -GenesisDefinition.' }
    & python -B (Join-Path $PSScriptRoot 'tools/build_recoil_ripple.py') $RecoilPack $GenesisDefinition (Join-Path $outputDirectory 'recoil_ripple.inc')
    if ($LASTEXITCODE) { throw 'Could not build the private recoil profile.' }
    $rippleFlags = @('-DCHLOE_AC_RECOIL=1')
}

if (-not $CompileOnly) {
$motionTest = Join-Path $outputDirectory 'character_motion_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static @rippleFlags (Join-Path $PSScriptRoot 'tests/character_motion_tests.cpp') -o $motionTest
if ($LASTEXITCODE) { throw 'Character motion test compilation failed' }
& $motionTest
if ($LASTEXITCODE) { throw 'Character motion regression checks failed' }
$scaleTest=Join-Path $outputDirectory 'render_scale_settings_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'tests\render_scale_settings_tests.cpp') -o $scaleTest
if($LASTEXITCODE -ne 0){throw 'Render-scale test compilation failed'}
& $scaleTest
if($LASTEXITCODE -ne 0){throw 'Render-scale tests failed'}
$upscalerPolicyTest = Join-Path $outputDirectory 'upscaler_policy_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'tests\upscaler_policy_tests.cpp') -o $upscalerPolicyTest
if ($LASTEXITCODE -ne 0) { throw 'Upscaler policy test compilation failed' }
& $upscalerPolicyTest
if ($LASTEXITCODE -ne 0) { throw 'Upscaler policy tests failed' }
$upscalerConfigurationTest = Join-Path $outputDirectory 'upscaler_configuration_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'tests\upscaler_configuration_tests.cpp') -o $upscalerConfigurationTest
if ($LASTEXITCODE -ne 0) { throw 'Upscaler configuration test compilation failed' }
& $upscalerConfigurationTest
if ($LASTEXITCODE -ne 0) { throw 'Upscaler configuration tests failed' }
& (Join-Path $PSScriptRoot 'tests\run_camera_switch_tests.ps1') -Compiler $Compiler
& python -B (Join-Path $PSScriptRoot 'tests\run_photo_studio_navigation_tests.py') --compiler $Compiler
if ($LASTEXITCODE -ne 0) { throw 'Photo Studio navigation tests failed' }
& (Join-Path $PSScriptRoot 'tests\run_hand_pose_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_shader_capture_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_performance_capture_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_aiming_hud_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_chloe_model_detail_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_shadow_resolution_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_body_gear_visibility_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_action_camera_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_interaction_camera_tests.ps1') -Compiler $Compiler
& $Compiler `
    -std=c++20 `
    -O2 `
    -Wall `
    -Wextra `
    -Wpedantic `
    -static `
    -static-libgcc `
    -static-libstdc++ `
    $testSource `
    -o $testOutput

if ($LASTEXITCODE -ne 0) {
    throw "Math test compilation failed with exit code $LASTEXITCODE"
}

& $testOutput
if ($LASTEXITCODE -ne 0) {
    throw "Math tests failed with exit code $LASTEXITCODE"
}

$playbackTest = Join-Path $outputDirectory 'photo_playback_state_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'tests\photo_playback_state_tests.cpp') -o $playbackTest
if ($LASTEXITCODE -ne 0) { throw 'Photo playback test compilation failed' }
& $playbackTest
if ($LASTEXITCODE -ne 0) { throw 'Photo playback ownership tests failed' }
& (Join-Path $PSScriptRoot 'tests\run_photo_playback_runtime_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_cinematic_rewind_input_tests.ps1') -Compiler $Compiler

$cinematicTest = Join-Path $outputDirectory 'cinematic_state_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'tests\cinematic_state_tests.cpp') -o $cinematicTest
if ($LASTEXITCODE -ne 0) { throw 'Cinematic state test compilation failed' }
& $cinematicTest
if ($LASTEXITCODE -ne 0) { throw 'Cinematic state tests failed' }

# Maintained read-only diagnostic; it is not injected into the game or DLL.
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    (Join-Path $PSScriptRoot 'tests\cinematic_state_readcheck.cpp') `
    -o (Join-Path $outputDirectory 'cinematic_state_readcheck.exe')
if ($LASTEXITCODE -ne 0) { throw 'Cinematic state diagnostic compilation failed' }

# Exercise the actual assembly detours and the guarded MinHook adapter in
# separate processes before linking those same tested dependency objects.
& (Join-Path $PSScriptRoot 'tests\run_native_taa_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_player_placement_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_cinematic_audio_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_cinematic_scene_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_cinematic_rewind_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_cinematic_rewind_coordinator_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_photo_freeze_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_focus_pause_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_camera_hook_install_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_reshade_imgui_abi_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_dlaa_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_body_pose_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_pose_library_bridge_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_eye_gaze_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_retained_breast_scale_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_diagnostic_history_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_expression_pose_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_tongue_controls_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_expression_selector_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_face_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_photo_thumbnail_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_pose_preview_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_face_export_job_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_camera_bookmarks_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_camera_bookmark_session_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_photo_camera_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_photo_projection_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_sun_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_photo_options_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_ultrawide_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_cutscene_photo_key_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_pose_editor_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_native_body_capture_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_pose_editor_store_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_cloth_pose_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_accessory_idle_tests.ps1') -Compiler $Compiler
& (Join-Path $PSScriptRoot 'tests\run_cinematic_rewind_attachments_tests.ps1') -Compiler $Compiler
$rawMouseTest = Join-Path $outputDirectory 'raw_mouse_input_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -isystem $ReShadeInclude `
    (Join-Path $PSScriptRoot 'tests\raw_mouse_input_tests.cpp') -luser32 -o $rawMouseTest
if ($LASTEXITCODE -ne 0) { throw 'Raw mouse test compilation failed' }
& $rawMouseTest
if ($LASTEXITCODE -ne 0) { throw 'Raw mouse focus tests failed' }
$minHookObjects = @('buffer.o', 'hook.o', 'trampoline.o', 'hde64.o') | ForEach-Object {
    Join-Path $outputDirectory "native_taa_tests\$_"
}

$photoExitTest = Join-Path $outputDirectory 'photo_exit_guard_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I "$minHook\include" `
    (Join-Path $PSScriptRoot 'tests\photo_exit_guard_tests.cpp') `
    @minHookObjects -o $photoExitTest
if ($LASTEXITCODE -ne 0) { throw 'Photo exit guard test compilation failed' }
& $photoExitTest
if ($LASTEXITCODE -ne 0) { throw 'Photo exit guard ordering tests failed' }

$folderTest = Join-Path $outputDirectory 'photo_folder_dialog_tests.exe'
& $Compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -static `
    -I "$minHook\include" `
    (Join-Path $PSScriptRoot 'tests\photo_folder_dialog_tests.cpp') `
    (Join-Path $PSScriptRoot 'tests\photo_folder_fixture.S') `
    (Join-Path $PSScriptRoot 'src\photo_folder_owner_hook.S') `
    @minHookObjects -luser32 -o $folderTest
if ($LASTEXITCODE -ne 0) { throw 'Photo folder dialog test compilation failed' }
& $folderTest
if ($LASTEXITCODE -ne 0) { throw 'Photo folder dialog tests failed' }
}
else {
    Write-Host 'Compile-only build requested. No test programs or test suites will run.'
    $minHookObjects = @(& (Join-Path $PSScriptRoot 'Build-NativeDependencies.ps1') -Compiler $Compiler)
}

& $Compiler `
    -std=c++20 `
    -O2 `
    -Wall `
    -Wextra `
    -Wpedantic `
    -shared `
    @captureFlags @rippleFlags `
    -static `
    -static-libgcc `
    -static-libstdc++ `
    '-Wl,--strip-all' `
    "-Wl,-Map,$outputDirectory\UnchartedPhotoModeFix.map" `
    -isystem $ReShadeInclude `
    -I "$minHook\include" `
    $source `
    (Join-Path $PSScriptRoot 'src\raw_mouse_input.cpp') `
    (Join-Path $PSScriptRoot 'src\native_taa_hooks.S') `
    (Join-Path $PSScriptRoot 'src\dlaa_refresh_hook.S') `
    (Join-Path $PSScriptRoot 'src\photo_folder_owner_hook.S') `
    (Join-Path $PSScriptRoot 'src\native_camera_recenter_hook.S') `
    (Join-Path $PSScriptRoot 'src\native_shadow_resolution_hook.S') `
    (Join-Path $PSScriptRoot 'src\native_ledge_damp_hook.S') `
    @minHookObjects `
    -lbcrypt `
    -luser32 `
    -lole32 -lwindowscodecs -luuid -lshell32 `
    -o $output

if ($LASTEXITCODE -ne 0) {
    throw "Compiler failed with exit code $LASTEXITCODE"
}

Get-Item -LiteralPath $output | Select-Object FullName, Length, LastWriteTime
Get-FileHash -Algorithm SHA256 -LiteralPath $output | Select-Object Algorithm, Hash
