# Uncharted Chloe Addon

The editable development source includes the recovered 1.0.19 rendering controls, the Nude Chloe appearance and footwear controls, independent secondary motion with directional recoil, the Queen's Ruby Bracelet refresh fix and supported-executable diagnostics. The versioned ZIP below is the historical 1.0.18 release.

- [Build the native add-ons](BUILD.md)
- [Prepare and verify the private character and skin](CHARACTER-APPEARANCE.md)
- [Configure and test secondary motion](CHARACTER-PHYSICS.md)
- [Diagnose game-build compatibility](COMPATIBILITY.md)
- [Recover an older add-on or embed exact source in future builds](tools/reshade-recovery/README.md)

## Historical 1.0.18 source archive

[Download the complete 1.0.18 source](Uncharted-Chloe-1.0.18-Source.zip?raw=true)

[Build instructions](BUILD.md)

The linked ZIP contains the source for **1.0.18**, uploaded to Nexus on 26 September 2026.

The ZIP contains all 571 files from the checked source review: both add-ons,
C++/assembly/HLSL sources, generated data, vendored build dependencies, tests,
review evidence and packaging code. Filenames are already normal; no email
filename restoration is necessary. Extract the ZIP, then follow the Compile
section of BUILD.md. Source is archived because one generated header exceeds
GitHub's browser upload limit when uploaded on its own.

Build comparison evidence is inside Evidence/build-verification.json and
BUILD-RESULT.txt. Both add-ons were previously rebuilt and matched the release
except for recorded build timestamps/checksums and the Photo diagnostic build
stamp. This package's files were hash-checked against that source review.

[Original Nexus mod](https://www.nexusmods.com/unchartedlegacyofthievescollection/mods/173)

Proprietary third-party NVIDIA/AMD runtime source is not owned or included by
this project; THIRD-PARTY.md inside the ZIP identifies those components.
Existing third-party licences are retained. No new project licence is granted
by this upload. No compiled game/add-on binaries, recordings or credentials
are included. See SECURITY-REVIEW.md in the ZIP for the earlier audit scope.
