"""Compile the actual camera startup functions against an isolated fake WinAPI.

No game process is opened. The fixture uses native bytes from the hash-verified
executable in a private sentinel image. Extraction deliberately fails if the
named source boundaries change: there is no separately maintained installer.
"""
import argparse
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from test_native_focus_pause import image as exact_native_image

PROJECT = Path(__file__).resolve().parents[1]


def between(text, first, last):
    if text.count(first) != 1 or text.count(last) != 1:
        raise ValueError(f"Startup extraction boundary changed: {first!r}")
    return text.split(first, 1)[1].split(last, 1)[0]


def prepare(directory):
    source_path = PROJECT / "src/dllmain.cpp"
    text = source_path.read_text(encoding="utf-8-sig")
    # The two adapters own independent initialization. Reject the exact
    # regression that left both meshes visible after a free-camera failure.
    appearance = text.index("if (!g_chloe_model_detail.install(")
    settings = text.index("if (!resolve_patch_targets())", appearance)
    manual = text.index("const bool manual_camera_ready =", settings)
    hud = text.index("if (!g_aiming_hud.install(", manual)
    if "return;" in text[manual:hud] or "g_initialization_state" in text[manual:hud]:
        raise ValueError("Optional free camera failure terminates independent character initialization")
    functions = "struct ThreadSuspension" + between(
        text, "struct ThreadSuspension", "bool on_reshade_open_overlay(")
    constants = "constexpr std::uintptr_t photo_mode_active_rva" + between(
        text, "constexpr std::uintptr_t photo_mode_active_rva", "struct SectionView")
    types = "using PhotoModeUpdate" + between(text, "using PhotoModeUpdate", "HMODULE g_addon_module")
    originals = "PhotoModeUpdate g_original_photo_mode_update" + between(
        text, "PhotoModeUpdate g_original_photo_mode_update", "std::atomic<bool> g_manual_camera_owned")
    (directory / "camera_startup_declarations.inc").write_text(
        constants + types + originals + "\nstd::uintptr_t g_game_base=0;\n", encoding="utf-8")
    (directory / "camera_startup_source.inc").write_text(functions, encoding="utf-8")

    # Check the actual signatures against the supported native executable. A
    # fixture populated solely from incorrect source constants would be circular.
    pe = exact_native_image()
    rvas = {name: int(value, 16) for name, value in re.findall(
        r"constexpr std::uintptr_t (\w+) = (0x[0-9A-Fa-f]+);", constants)}
    signatures = []
    for rva, values in re.findall(r"matches_bytes\((\w+), \{([^}]+)\}\)", functions):
        offset = int(rva, 16) if rva.startswith("0x") else rvas[rva]
        data = bytes(int(value, 16) for value in re.findall(r"0x[0-9A-Fa-f]+", values))
        if pe.get_data(offset, len(data)) != data:
            raise ValueError(f"Camera guard differs from native executable at {offset:X}")
        signatures.append((offset, data))
    if len(signatures) != 11:
        raise ValueError("Camera guard inventory changed; update fixture coverage")
    raw = re.search(r"expected_photo_update_prologue = \{([^}]+)\}", constants).group(1)
    prologue = bytes(int(value, 16) for value in re.findall(r"0x[0-9A-Fa-f]+", raw))
    if pe.get_data(rvas["photo_mode_update_rva"], len(prologue)) != prologue:
        raise ValueError("Camera trampoline prologue differs from native executable")
    with (directory / "native-camera-signatures.bin").open("wb") as stream:
        stream.write(struct.pack("<I", len(signatures)))
        for rva, data in signatures:
            stream.write(struct.pack("<II", rva, len(data)) + data)
    return source_path, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default="x86_64-w64-mingw32-clang++")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="camera-hook-install-") as temporary:
        directory = Path(temporary)
        source_path, source_text = prepare(directory)
        executable = directory / "camera_hook_install_tests.exe"
        subprocess.run([args.compiler, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Wpedantic",
                        "-Werror", "-Wno-unused-const-variable", "-static", "-I", str(directory),
                        str(PROJECT / "tests/camera_hook_install_tests.cpp"), "-o", str(executable)], check=True)
        subprocess.run([str(executable), str(directory / "native-camera-signatures.bin")], check=True)
        if source_path.read_text(encoding="utf-8-sig") != source_text:
            raise RuntimeError("Source changed during startup fixture; rerun against the final checkpoint")


if __name__ == "__main__":
    main()
