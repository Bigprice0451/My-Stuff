# Build the current development add-ons

Open PowerShell at the repository root with LLVM-MinGW's `x86_64-w64-mingw32-clang++` on PATH. The two directories use the same vendored ReShade headers and MinHook sources.

```powershell
& ./UnchartedChloeGear/build.ps1 -CompileOnly
& ./UnchartedPhotoModeFix/build.ps1 -CompileOnly
```

Each script writes its add-on into its own `build` directory. For standalone motion, equipment and compatibility checks see [secondary motion](CHARACTER-PHYSICS.md) and [compatibility](COMPATIBILITY.md). The complete historical harness also uses local retail game fixtures. Build the separate private actor archive using [the character instructions](CHARACTER-APPEARANCE.md).

# Build the 1.0.18 addons

## Requirements

- Windows x64, PowerShell, Python 3 on PATH (`python --version`).
- LLVM-MinGW **20260616 UCRT x86_64**, LLVM 22.1.8:
  https://github.com/mstorsjo/llvm-mingw/releases/tag/20260616
  Download the `llvm-mingw-20260616-ucrt-x86_64.zip` toolchain separately.
- The included ReShade headers, ImGui header, MinHook 1.3.4 sources and generated
  pose/expression/shader headers are all the build dependencies. No game SDK,
  installed game, paid authoring assets, administrator rights, runtime DLLs or
  internet connection is required after the compiler is available.

## Restore text-review filenames (email ZIP only)

Extract the ZIP to a new local folder. Review the source first. From its root,
run the following in PowerShell. It restores ONLY filenames recorded in the
manifest, checks SHA-256, refuses overwrites, and does not execute scripts:

```powershell
$ErrorActionPreference = 'Stop'
$reviewRoot = (Get-Location).Path
$manifest = Get-Content -Raw -LiteralPath '.\EMAIL-SOURCE-MANIFEST.json' | ConvertFrom-Json
foreach ($entry in $manifest.files) {
    $reviewPath = [IO.Path]::GetFullPath((Join-Path $reviewRoot $entry.review_path))
    $originalPath = [IO.Path]::GetFullPath((Join-Path $reviewRoot $entry.original_path))
    $prefix = $reviewRoot.TrimEnd('\') + '\'
    if (-not $reviewPath.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase) -or
        -not $originalPath.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) { throw 'Unsafe path' }
    $inputPath = if (Test-Path -LiteralPath $reviewPath) { $reviewPath } else { $originalPath }
    if ((Get-FileHash -LiteralPath $inputPath -Algorithm SHA256).Hash.ToLower() -ne $entry.sha256) { throw "Hash mismatch: $inputPath" }
    if ($entry.review_path -ne $entry.original_path -and (Test-Path -LiteralPath $reviewPath)) {
        if (Test-Path -LiteralPath $originalPath) { throw "Refusing overwrite: $originalPath" }
        Move-Item -LiteralPath $reviewPath -Destination $originalPath
    }
}
```

The separate local `Full source` folder already has the original names.

## Compile

Keep `UnchartedChloeGear` and `UnchartedPhotoModeFix` beside each other. In
PowerShell at their parent directory (adjust ONLY the compiler location):

```powershell
$compiler = 'C:\Tools\llvm-mingw-20260616-ucrt-x86_64\bin\x86_64-w64-mingw32-clang++.exe'
& .\UnchartedChloeGear\build.ps1 -Compiler $compiler -CompileOnly
& .\UnchartedPhotoModeFix\build.ps1 -Compiler $compiler -CompileOnly -PerformanceCapture
```

Use a development environment whose policy permits reviewed local scripts.
Do not disable antivirus, create exclusions, or install certificates.
If a downloaded source ZIP carries Windows' Internet-origin mark, use its
Properties > Unblock only after reviewing/verifying this source package.

Outputs:

- `UnchartedChloeGear/build/UnchartedChloeGear.addon64`
- `UnchartedPhotoModeFix/build/UnchartedPhotoModeFix.addon64`
- A linker map alongside each file.

`-CompileOnly` skips the broad authoring-test suite. The Photo build still
checks the HLSL/generated-header source hash and builds its guarded MinHook
dependency. `-PerformanceCapture` matches the shipped recorder-enabled build;
the probes remain idle until the recorder requests them. No installation,
game launch or privileged operation occurs. The two builds can run sequentially.

The checked-in generated headers are part of the complete compiler input;
there is no need to regenerate them. Shader edits require the supplied
`tools/build_shadow_blend.py` and a compatible Microsoft DXC distribution.

## Verify and distinguish the original from a rebuild

`Evidence/source-origin-hashes.json` pins the original copied source bytes.
The Photo source is from the sealed BDEE93 release snapshot. Gear is from the
unchanged 1.0.13 source snapshot used by 1.0.18. `Evidence/build-verification.json`
records an independent build from the email-source copy, when supplied.

Original shipped SHA-256 values:

- Photo: `bdee93ca8d1de9d7099bffa301c4fdf64824c4b3c5f407bb1859ee1804691895`
- Gear: `d59766f824eba0d6c1257811c9b3cdcebbab56b6c675ee4a5b7144626ce865b3`

PE timestamps and compiler versions can change whole-file hashes. A successful
compile is not automatically a byte-identical rebuild. The verification record
states exactly what was compared. Generated addon files are never run by this
review procedure. Packaging utilities are included for inspection and historical
release maintenance; their authoring/seal/preview/runtime inputs are external.
They are not necessary for either addon build. Obtain the already-built runtime
and visual assets from Nexus file 358 when inspecting the full released package.
