"""Run the original menu decision in a private child process, never the game.

Only the proposed one-byte branch displacement differs in the second run. The
wrapper supplies native register inputs and reads DIL at the original join.
This proves the local menu decision, not live Alt+Tab or the entire menu graph.
"""
import ctypes as ct
import hashlib
import itertools
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import unittest

PROJECT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT.parent / "analysis-libs"))
import pefile

GAME = Path(r"Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe")
SHA = "d6aeafb1ad7ec428cc0b4849fd45b0dfb1349e00142b7911d63b407aa4c1a73a"
START, END, PATCH = 0x82E843, 0x82E884, 0x82E87B
FOCUS, OPTIONS = 0x37ED3C8, 0x3FE1070


def image():
    data = GAME.read_bytes()
    if hashlib.sha256(data).hexdigest() != SHA:
        raise ValueError("Unsupported exact executable")
    pe = pefile.PE(data=data, fast_load=True)
    if pe.OPTIONAL_HEADER.SizeOfImage != 0x7047000:
        raise ValueError("Unsupported image size")
    source = (PROJECT / "src/native_focus_pause_patch.hpp").read_text()
    guards = re.findall(r"\{(0x[0-9A-Fa-f]+),\{([^}]+)\},(\d+)\}", source)
    if len(guards) != 5:
        raise ValueError("Focus patch guard count changed")
    for rva, raw, size in guards:
        values = bytes(int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", raw))
        if len(values) != int(size) or pe.get_data(int(rva, 16), int(size)) != values:
            raise ValueError(f"Native focus guard differs: {rva}")
    return pe


def child():
    pe = image()
    k = ct.WinDLL("kernel32", use_last_error=True)
    k.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.c_ulong]
    k.VirtualAlloc.restype = ct.c_void_p
    k.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.POINTER(ct.c_ulong)]
    k.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong]
    k.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
    size = pe.OPTIONAL_HEADER.SizeOfImage
    base = k.VirtualAlloc(None, size, 0x3000, 4)
    if not base:
        raise ct.WinError(ct.get_last_error())
    native_input = ct.create_string_buffer(bytes([0xA5]) * 0x1000)
    native_options = ct.create_string_buffer(bytes([0x5A]) * 0x5000)
    inp, opts = ct.addressof(native_input), ct.addressof(native_options)
    original = pe.get_data(START, END - START)
    patched = bytearray(original)
    assert patched[PATCH - START] == 5
    patched[PATCH - START] = 0
    assert [i for i, pair in enumerate(zip(original, patched)) if pair[0] != pair[1]] == [PATCH - START]

    def put(address, fmt, *values):
        ct.memmove(address, struct.pack("<" + fmt, *values), struct.calcsize("<" + fmt))

    def protect(address, length, value):
        old = ct.c_ulong()
        if not k.VirtualProtect(address, length, value, ct.byref(old)):
            raise ct.WinError(ct.get_last_error())

    try:
        # Save every nonvolatile register used by the native fragment. Its only
        # live incoming scalar is AL, supplied by the first Windows ABI arg.
        wrapper = (b"\x53\x56\x57\x41\x57\x89\xc8" +
                   b"\x48\xbe" + struct.pack("<Q", inp) +
                   b"\x48\xbb" + struct.pack("<Q", inp) +
                   b"\xbf\x08\x00\x00\x00\x45\x31\xff" +
                   b"\xff\x25\x00\x00\x00\x00" + struct.pack("<Q", base + START))
        ct.memmove(base + 0x1000, wrapper, len(wrapper))
        tail = b"\x40\x0f\xb6\xc7\x41\x5f\x5f\x5e\x5b\xc3"
        ct.memmove(base + END, tail, len(tail))
        protect(base + 0x1000, 4096, 0x20)
        put(base + OPTIONS, "Q", opts)
        decision = ct.CFUNCTYPE(ct.c_uint32, ct.c_uint32)(base + 0x1000)
        cases = checks = 0
        for modified, code in ((False, original), (True, patched)):
            protect(base + START, END - START + len(tail), 4)
            ct.memmove(base + START, bytes(code), len(code))
            protect(base + START, END - START + len(tail), 0x20)
            k.FlushInstructionCache(ct.c_void_p(-1), base, size)
            for binding, held, button, focus, option in itertools.product(
                    (0, 1), (0, 1 << 14, 1 << 13), (0, 8, 1), (0, 1), (0, 1, -1, 7)):
                put(inp + 0xE0, "I", held)
                put(inp + 0xCE0, "I", button)
                put(opts + 0x4764, "i", option)
                put(base + FOCUS, "B", focus)
                input_before = bytes(native_input)
                options_before = bytes(native_options)
                focus_before = ct.string_at(base + FOCUS - 8, 17)
                pointer_before = ct.string_at(base + OPTIONS - 8, 24)
                explicit = (binding and not (held & (1 << 14))) or bool(button & 8)
                expected = bool(explicit or (not modified and focus and option != 0))
                actual = decision(binding)
                assert actual == expected, (modified, binding, held, button, focus, option, actual)
                assert bytes(native_input) == input_before
                assert bytes(native_options) == options_before
                assert ct.string_at(base + FOCUS - 8, 17) == focus_before
                assert ct.string_at(base + OPTIONS - 8, 24) == pointer_before
                assert ct.string_at(base + START, len(code)) == bytes(code)
                cases += 1
                checks += 6
        print(json.dumps(dict(cases=cases, checks=checks, game_process_access=False,
                              original_branch=True, patched_branch=True, saved_options_unchanged=True)))
    finally:
        k.VirtualFree(base, 0, 0x8000)


class NativeFocusPauseTests(unittest.TestCase):
    def test_exact_header_signatures(self):
        image()

    @unittest.skipUnless(sys.platform == "win32", "Windows x64 native fixture")
    def test_original_and_patched_pause_decision(self):
        result = subprocess.run([sys.executable, "-B", __file__, "--child"],
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["cases"], 288)
        self.assertEqual(report["checks"], 1728)
        self.assertTrue(report["saved_options_unchanged"])


if __name__ == "__main__":
    if "--child" in sys.argv:
        child()
    else:
        unittest.main()
