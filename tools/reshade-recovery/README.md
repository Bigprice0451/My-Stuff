# ReShade Source Recovery

Run these commands with Python 3.11 or newer from this folder. They use separate output paths. Existing add-ons and source trees remain available.

## Recover a legacy add-on

    python recover.py decompile "D:\path\MyEffect.addon64" "D:\work\MyEffect-recovered"

The tool runs the local Ghidra installation headlessly and records a SHA-256 fingerprint of the input in the terminal output. The output contains reconstructed C-like pseudocode, an address-to-function index and an analysis log. Look up a distinctive UI string in the reconstruction or inspect the functions listed in the index. Stripped symbols, optimized or inlined code and unsupported functions limit recovery. A clean rebuild of a legacy add-on generally requires the matching source and SDK.

The default Ghidra and Java installations live under D:\Tools\REA. Pass --ghidra to select a different Ghidra installation. Allow enough disk space for a temporary analysis database. Ghidra removes that database when the export finishes.

## Preserve exact source for future builds

Build from a clean Git checkout. Ensure the committed files include the build script and every required source, along with dependency versions and license notices. Ordinary ignored build output can stay in that checkout. Review the committed tree before publishing. The whole tree travels with the add-on.

    python recover.py pack "D:\build\MyEffect.addon64" "D:\src\MyEffect" "D:\release\MyEffect.addon64"
    python recover.py extract "D:\release\MyEffect.addon64" "D:\work\MyEffect-source.zip"

Pack an unsigned PE binary and use the packed file when calculating the final release hash. The packed file contains the original binary bytes followed by an archive of the committed Git blobs. Binary and archive digests let extraction detect accidental damage. The commit ID records the selected source. Build provenance still depends on packing the binary that came from that checkout. The current format supports standalone unsigned add-ons. Submodules need their own sources or a vendored checkout. Signing or other post-pack modifications can affect discovery of the appended archive.

To run the integrity test, supply an unsigned add-on and an existing scratch directory on D:.

    python test_recovery.py "D:\build\MyEffect.addon64" "D:\Codex Temporary"
