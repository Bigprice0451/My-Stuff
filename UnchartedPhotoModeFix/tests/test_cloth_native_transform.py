"""Execute the exact original affine export leaf in an isolated child, never the game."""
import ctypes as ct
import hashlib
import json
from pathlib import Path
import random
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]


def native_child():
    sys.path.insert(0, str(ROOT / "analysis-libs"))
    sys.path.insert(0, str(ROOT / "PoseLibrary"))
    import pefile
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    from read_native_pose_state import GAME, GAME_SHA256
    with GAME.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != GAME_SHA256:
            raise ValueError("Unsupported executable")
    pe = pefile.PE(str(GAME), fast_load=True)
    code = bytearray(pe.get_data(0x218AC90, 0x1DB))
    if hashlib.sha256(code).hexdigest() != "4d337b190f091553e6477fac5974a0efc4cee1d326d8e0b5c49edfacec772ac2":
        raise ValueError("Native affine export changed")
    instructions = list(Cs(CS_ARCH_X86, CS_MODE_64).disasm(code, 0x218AC90))
    if any(i.mnemonic == "call" for i in instructions) or [i.address for i in instructions if "rip" in i.op_str] != [0x218AC9A]:
        raise ValueError("Unexpected external native dependency")
    constant = pe.get_data(0x2895A90, 16)
    if constant != struct.pack("<4f", 0, 0, 0, 1):
        raise ValueError("Native homogeneous constant changed")
    # The sole RIP-relative dependency is copied directly after the leaf.
    struct.pack_into("<i", code, 14, 0x1E0 - 0x12)
    payload = bytes(code) + bytes(0x1E0-len(code)) + constant
    kernel = ct.WinDLL("kernel32", use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.c_ulong]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong]
    allocation = kernel.VirtualAlloc(None, len(payload), 0x3000, 4)
    if not allocation:
        raise OSError("Isolated allocation failed")
    try:
        ct.memmove(allocation, payload, len(payload))
        old = ct.c_ulong()
        if not kernel.VirtualProtect(allocation, len(payload), 0x20, ct.byref(old)):
            raise OSError("Cannot execute isolated fixture")
        kernel.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
        kernel.FlushInstructionCache(ct.c_void_p(-1), allocation, len(payload))
        export = ct.CFUNCTYPE(None, ct.c_uint16, ct.c_void_p, ct.c_void_p, ct.c_void_p)(allocation)
        random.seed(321)
        for _ in range(200):
            root = [random.uniform(-3, 3) for _ in range(12)]
            solved = [random.uniform(-3, 3) for _ in range(16)]
            src = (ct.c_float*16)(*solved)
            obj = (ct.c_float*12)(*root)
            out = (ct.c_float*20)(*[999.0]*20)
            export(1, src, obj, out)
            affine = [[solved[r*4+c]*solved[12+c] if c<3 else solved[r*4+3] for c in range(4)] for r in range(3)]
            expected = []
            for c in range(4):
                for r in range(4):
                    if r == 3:
                        expected.append(float(c == 3))
                    else:
                        expected.append(sum(root[r*4+k]*affine[k][c] for k in range(3)) + (root[r*4+3] if c==3 else 0))
            if any(abs(out[i]-expected[i]) > 0.0001 for i in range(16)) or list(out)[16:] != [999.0]*4:
                raise AssertionError("Native source rows / scale / world root / output columns differ")
        print(json.dumps({"native_cases":200, "scale_applies_to_xyz_only":True, "object_root_applied":True}))
    finally:
        kernel.VirtualFree(allocation, 0, 0x8000)


class NativeClothTransformTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "win32", "Windows native leaf fixture")
    def test_exact_original_leaf(self):
        result = subprocess.run([sys.executable, "-B", __file__, "--native-child"], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertEqual(json.loads(result.stdout)["native_cases"], 200)


if __name__ == "__main__":
    native_child() if "--native-child" in sys.argv else unittest.main()
