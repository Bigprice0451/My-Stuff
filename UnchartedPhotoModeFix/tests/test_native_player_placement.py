"""Native message and destination-copy evidence, in an isolated test process.

These tests do not attach to tll.exe, send an event, query its world, or relocate
any actor. They execute only the original message constructor, the bounded
append path, and the self-contained animation-parameter copy routine.
"""
import ctypes as ct
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "PoseLibrary"))
sys.path.insert(0, str(ROOT / "analysis-libs"))
from read_native_pose_state import GAME, GAME_SHA256

LEAVES = {
    "initialize": (0x1E3750, 0xCF, "74c54278bea52c4464162f5454937509b6d13dd8a80f81d1f6e4bc2973ea2485"),
    "append": (0x1E36A0, 0xB0, "d9c6bbaa4914c69b792ac6dfa408f7f3a8751ec81639ac1958391e6f4d77e755"),
    "copy_params": (0x1E48BD0, 0x4AA, "74c2813a98c32ccd36e1b3846ee0648ec8409d7ce68bc86c2bc9d48c261a905d"),
}


def executable():
    import pefile
    with GAME.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != GAME_SHA256:
            raise ValueError("Unsupported tll.exe; no native test code executed")
    return pefile.PE(str(GAME), fast_load=True)


def native_child():
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    pe = executable()
    blocks = {}
    for name, (rva, size, expected) in LEAVES.items():
        code = pe.get_data(rva, size)
        if hashlib.sha256(code).hexdigest() != expected:
            raise ValueError(f"Native {name} routine differs")
        blocks[name] = bytearray(code)
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    if any(i.mnemonic == "call" or "rip" in i.op_str
           for i in decoder.disasm(blocks["copy_params"], 0)):
        raise ValueError("Parameter copy is no longer a self-contained leaf")

    # The constructor's single RIP dependency is the game's default BoxedValue.
    # Append's error branch has external dependencies: count is asserted below
    # before every call, so that branch must never be entered in this fixture.
    payload = bytearray(0x1000)
    offsets = {"initialize": 0, "append": 0x100, "copy_params": 0x200}
    initialize = blocks["initialize"]
    rip_ops = [i for i in decoder.disasm(initialize, 0) if "rip" in i.op_str]
    if len(rip_ops) != 1 or rip_ops[0].address != 0xE:
        raise ValueError("Message constructor dependency changed")
    struct.pack_into("<i", initialize, 0x12, 0x800 - 0x16)
    for name, code in blocks.items():
        payload[offsets[name]:offsets[name]+len(code)] = code
    payload[0x800:0x810] = pe.get_data(0x67071D8, 16)

    kernel = ct.WinDLL("kernel32", use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.c_ulong]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong]
    kernel.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
    allocation = kernel.VirtualAlloc(None, len(payload), 0x3000, 4)
    if not allocation:
        raise OSError("Cannot allocate isolated native message fixture")
    try:
        ct.memmove(allocation, bytes(payload), len(payload))
        old = ct.c_ulong()
        if not kernel.VirtualProtect(allocation, len(payload), 0x20, ct.byref(old)):
            raise OSError("Cannot make isolated fixture executable")
        kernel.FlushInstructionCache(ct.c_void_p(-1), allocation, len(payload))
        initialize = ct.CFUNCTYPE(ct.c_void_p, ct.c_void_p, ct.c_uint32, ct.c_void_p)(allocation)
        append = ct.CFUNCTYPE(None, ct.c_void_p, ct.c_void_p)(allocation + offsets["append"])
        copy = ct.CFUNCTYPE(ct.c_void_p, ct.c_void_p, ct.c_void_p)(allocation + offsets["copy_params"])
        message = ct.create_string_buffer(bytes([0xA5])*0x150)
        sender = ct.create_string_buffer(bytes(range(16)))
        returned = initialize(message, 0x2257D603, sender)
        assert returned == ct.addressof(message)
        assert struct.unpack_from("<I", message, 0)[0] == 0x2257D603
        assert message.raw[8:0x18] == sender.raw[:16]
        assert message.raw[0x18:0x28] == bytes(payload[0x800:0x810])
        assert struct.unpack_from("<HH", message, 0x128) == (0, 0)
        assert message.raw[0x130:] == bytes([0xA5])*0x20 + b"\0"
        locator = ct.create_string_buffer(bytes(range(80)))
        for index in range(16):
            assert struct.unpack_from("<h", message, 0x128)[0] == index < 16
            value = struct.pack("<QII", ct.addressof(locator), index, 0xD)
            argument = ct.create_string_buffer(value)
            append(message, argument)
            assert message.raw[0x28+16*index:0x38+16*index] == value
            assert struct.unpack_from("<h", message, 0x128)[0] == index + 1
        assert message.raw[0x130:] == bytes([0xA5])*0x20 + b"\0"
        assert locator.raw[:80] == bytes(range(80))

        source_bytes = bytes((index*37+11)%256 for index in range(0x110))
        source = ct.create_string_buffer(source_bytes)
        destination = ct.create_string_buffer(bytes([0xC3])*0x130)
        assert copy(destination, source) == ct.addressof(destination)
        assert source.raw[:0x110] == source_bytes
        assert destination.raw[0xA0:0xF0] == source_bytes[0xA0:0xF0]
        assert destination.raw[0x108:] == bytes([0xC3])*0x28 + b"\0"
        copied_locator = destination.raw[0xA0:0xF0]
        ct.memset(ct.addressof(source), 0, 0x110)
        assert destination.raw[0xA0:0xF0] == copied_locator
        print(json.dumps({"native_message_arguments": 16, "locator_copy_bytes": 80,
                          "source_lifetime_independent": True,
                          "player_dispatch_tested": False}))
    finally:
        kernel.VirtualFree(allocation, 0, 0x8000)


class NativePlacementEvidenceTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "win32", "Windows x64 native fixture")
    def test_original_message_and_destination_copy(self):
        result = subprocess.run([sys.executable, "-B", __file__, "--native-child"],
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["native_message_arguments"], 16)
        self.assertTrue(report["source_lifetime_independent"])
        self.assertFalse(report["player_dispatch_tested"])

    def test_actual_teleport_animation_is_bindpose(self):
        pe = executable()
        self.assertEqual(pe.get_data(0x292F198, 9), b"bindpose\0")
        self.assertEqual(pe.get_data(0xDCEEF0, 7), bytes.fromhex("488d0da102b601"))


if __name__ == "__main__":
    native_child() if "--native-child" in sys.argv else unittest.main()
