"""Run the original Chloe hierarchy programs in an isolated test process.

This never loads a DLL, attaches to the game, or calls a live engine. Native
pure hierarchy bytecode and mathematical routines execute on private buffers.
Custom game-specific callbacks are absent, as permitted by the native VM.
"""
import ctypes as ct
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "PoseLibrary"))
sys.path.insert(0, str(ROOT / "analysis-libs"))
import native_pose_format as fmt

CHILD_RIGS = {
    "hair": ("chloe-hair-cloth.pak", "2a79929e2e493a715f3718d00003caf7aca80346f1f85cf3926416a4557d8b22", 109),
    "messy_hair": ("chloe-messy-hair-cloth.pak", "4c09ff86c501d1c62d557e5f31087e1d676d46206e6f4b7341236e46570acf13", 104),
    "necklace": ("chloe-necklace-cloth.pak", "6bb0bc8cbb5b9b1e6318d4a82802b71ae2b3d5306af45178be447f8c3b44bbbd", 46),
}


def native_child():
    import pefile
    from read_native_pose_state import GAME, GAME_SHA256
    with GAME.open("rb") as file:
        if hashlib.file_digest(file, "sha256").hexdigest() != GAME_SHA256:
            raise ValueError("Unsupported executable")
    pe = pefile.PE(str(GAME), fast_load=True)
    rig = sys.argv[sys.argv.index("--rig") + 1] if "--rig" in sys.argv else "base"
    filename, digest, count = CHILD_RIGS[rig] if rig != "base" else ("chloe-base.pak", fmt.PAK_SHA256, 205)
    pak = fmt.Pak(fmt.ORIGINAL_PAK.parent / filename)
    if hashlib.sha256(pak.data).hexdigest() != digest:
        raise ValueError("Unsupported original hierarchy")
    resource = next(r for r in pak.resources if r["type"] == "JOINT_HIERARCHY")
    hierarchy_offset = pak.pointer(resource["address"] + 0x40)
    hierarchy_size = pak.u32(hierarchy_offset + 0xC)
    hierarchy = ct.create_string_buffer(pak.data[hierarchy_offset:hierarchy_offset + hierarchy_size])
    segment = ct.addressof(hierarchy) + struct.unpack_from("<I", hierarchy, 0x2C)[0]
    named_count, direct_count = struct.unpack_from("<HH", hierarchy, segment - ct.addressof(hierarchy) + 0x10)
    if (named_count, direct_count) != (count, 89 if rig == "base" else count):
        raise ValueError("Unsupported Chloe segment")
    segment_offset = segment - ct.addressof(hierarchy)
    first_program = struct.unpack_from("<H", hierarchy, segment_offset + 6)[0]
    program_count = hierarchy[segment_offset + 0xF][0]
    table = hierarchy_offset + pak.u32(hierarchy_offset + 0x34)
    opcodes = set()
    for index in range(first_program, first_program + program_count):
        command = hierarchy_offset + pak.u32(table + index * 8 + 4)
        for _ in range(4096):
            word = pak.unpack("H", command)[0]
            if not word & 0xFF:
                break
            opcodes.add(word & 0xFF)
            command += 2 + (word >> 8) * 2
        else:
            raise ValueError("Unterminated native hierarchy program")
    kernel = ct.WinDLL("kernel32", use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.c_ulong]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong]
    kernel.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
    image_size = pe.OPTIONAL_HEADER.SizeOfImage
    image = kernel.VirtualAlloc(None, image_size, 0x3000, 4)
    if not image:
        raise OSError("Cannot allocate isolated hierarchy image")
    handler_type = ct.WINFUNCTYPE(ct.c_long, ct.c_void_p)

    @handler_type
    def report_fault(pointers):
        exception, context = struct.unpack("<QQ", ct.string_at(pointers, 16))
        code = struct.unpack("<I", ct.string_at(exception, 4))[0]
        if code != 0xC0000005:
            return 0
        values = struct.unpack("<17Q", ct.string_at(context + 0x78, 17 * 8))
        names = ("rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", "rip")
        report = dict(zip(names, (hex(value) for value in values)))
        report["native_rva"] = hex(values[-1] - image)
        report["stack"] = [hex(x) for x in struct.unpack("<12Q", ct.string_at(values[4], 96))]
        report["image"] = hex(image)
        os.write(2, (json.dumps(report) + "\n").encode())
        kernel.ExitProcess(2)
        return 0

    kernel.AddVectoredExceptionHandler.argtypes = [ct.c_ulong, handler_type]
    kernel.AddVectoredExceptionHandler.restype = ct.c_void_p
    kernel.RemoveVectoredExceptionHandler.argtypes = [ct.c_void_p]
    handler = kernel.AddVectoredExceptionHandler(1, report_fault)
    joint_storage = None
    try:
        # Copy sections as data, not through the Windows image loader. No entry
        # point, TLS callback, imported function, or game initialization runs.
        for section in pe.sections:
            raw = section.get_data()
            ct.memmove(image + section.VirtualAddress, raw, len(raw))
        for opcode in sorted(op for op in opcodes if op < 128):
            rva = 0x3026D20 + opcode * 8
            pointer = struct.unpack("<Q", pe.get_data(rva, 8))[0]
            if pointer:
                if not pe.OPTIONAL_HEADER.ImageBase <= pointer < pe.OPTIONAL_HEADER.ImageBase + image_size:
                    raise ValueError("Native opcode target outside supported executable")
                struct.pack_into("<Q", (ct.c_char * 8).from_address(image + rva), 0,
                                 image + pointer - pe.OPTIONAL_HEADER.ImageBase)
        # Only the stack-cookie check is substituted. There is no native engine
        # state in this process; the exact evaluator's prologue remains intact.
        ct.memmove(image + 0x24EAB30, b"\xC3", 1)
        # The pure math graph calls the CRT sqrtf thunk. Supply the equivalent
        # SSE scalar operation locally, rather than resolving arbitrary imports.
        ct.memmove(image + 0x24ED268, bytes.fromhex("F3 0F 51 C0 C3"), 5)
        old = ct.c_ulong()
        if not kernel.VirtualProtect(image, image_size, 0x20, ct.byref(old)):
            raise OSError("Cannot protect isolated native image")
        kernel.FlushInstructionCache(ct.c_void_p(-1), image, image_size)
        evaluate = ct.CFUNCTYPE(ct.c_void_p, ct.c_void_p, ct.c_void_p)(image + 0x217B630)

        capacity = direct_count if "--old-direct-capacity" in sys.argv else named_count
        joint_storage = kernel.VirtualAlloc(None, 0x4000, 0x3000, 4)
        if not joint_storage or not kernel.VirtualProtect(joint_storage + 0x3000, 0x1000, 1, ct.byref(old)):
            raise OSError("Cannot allocate exact-capacity guard-page fixture")
        # The last permitted byte is immediately before PAGE_NOACCESS. The
        # legacy89 capacity deterministically catches the real native overrun.
        joints = (ct.c_char * (capacity * 48)).from_address(joint_storage + 0x3000 - capacity * 48)
        bind = hierarchy_offset + pak.u32(hierarchy_offset + 0x20)
        ct.memmove(joints, pak.data[bind:bind + direct_count * 48], direct_count * 48)
        before = joints.raw
        worlds = ct.create_string_buffer(65536)
        # Both the input and procedural float ranges are owned local storage.
        floats = ct.create_string_buffer(65536)
        float_offset = hierarchy_offset + pak.u32(hierarchy_offset + 0x24)
        float_count = pak.unpack("H", hierarchy_offset + 0x1E)[0]
        ct.memmove(floats, pak.data[float_offset:float_offset + float_count * 4], float_count * 4)
        workspace = ct.create_string_buffer(65536)
        arena = ct.create_string_buffer(128)
        struct.pack_into("<Q", arena, 0, ct.addressof(workspace))
        processing = ct.create_string_buffer(128)
        for offset, address in ((0, ct.addressof(arena)), (0x28, ct.addressof(hierarchy)),
                                (0x30, ct.addressof(workspace)), (0x38, segment),
                                (0x50, ct.addressof(joints)), (0x58, ct.addressof(worlds)),
                                (0x60, ct.addressof(floats)), (0x68, ct.addressof(floats))):
            struct.pack_into("<Q", processing, offset, address)
        context_before = processing.raw
        result = ct.c_uint(999)
        returned = evaluate(ct.byref(result), processing)
        if returned != ct.addressof(result) or result.value:
            raise AssertionError("Original evaluator result/ABI changed")
        changed = [i for i, (a, b) in enumerate(zip(before, joints.raw)) if a != b]
        if processing.raw != context_before:
            raise AssertionError("Native evaluator changed processing context")
        print(json.dumps({"rig": rig, "program_count": program_count,
                          "named_count": named_count, "direct_count": direct_count,
                          "guarded_joint_capacity": capacity,
                          "changed_bytes": len(changed), "last_changed_offset": max(changed, default=-1),
                          "changed_direct_inputs": sorted({i // 48 for i in changed if i < direct_count * 48}),
                          "writes_beyond_direct_inputs": any(i >= direct_count * 48 for i in changed),
                          "writes_within_named_capacity": all(i < named_count * 48 for i in changed),
                          "native_result": result.value, "processing_unchanged": True}))
    finally:
        kernel.RemoveVectoredExceptionHandler(handler)
        if joint_storage:
            kernel.VirtualFree(joint_storage, 0, 0x8000)
        kernel.VirtualFree(image, 0, 0x8000)
        pe.close()


class NativeHierarchyTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "win32", "Exact Windows x64 fixture")
    def test_flat_child_programs_fit_their_complete_named_workspace(self):
        for rig, (_, _, count) in CHILD_RIGS.items():
            with self.subTest(rig=rig):
                result = subprocess.run([sys.executable, "-B", str(Path(__file__).resolve()),
                                         "--native-child", "--rig", rig],
                                        capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                report = json.loads(result.stdout)
                self.assertEqual(report["named_count"], count)
                self.assertEqual(report["direct_count"], count)
                self.assertTrue(report["processing_unchanged"])
                self.assertFalse(report["writes_beyond_direct_inputs"])
                self.assertEqual(report["changed_direct_inputs"], [])

    @unittest.skipUnless(sys.platform == "win32", "Exact Windows x64 fixture")
    def test_original_chloe_programs_require_named_joint_workspace(self):
        result = subprocess.run([sys.executable, "-B", str(Path(__file__).resolve()), "--native-child"],
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        report = json.loads(result.stdout)
        self.assertTrue(report["writes_beyond_direct_inputs"])
        self.assertTrue(report["writes_within_named_capacity"])
        self.assertTrue(report["processing_unchanged"])
        self.assertEqual(report["changed_direct_inputs"], [])
        self.assertEqual(report["last_changed_offset"], 205 * 48 - 1)

    @unittest.skipUnless(sys.platform == "win32", "Exact Windows x64 fixture")
    def test_original_program_reproduces_the_old_89_record_overflow(self):
        result = subprocess.run([sys.executable, "-B", str(Path(__file__).resolve()),
                                 "--native-child", "--old-direct-capacity"],
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        report = json.loads(result.stderr)
        self.assertTrue(0x2180000 <= int(report["native_rva"], 16) < 0x21A0000,
                        "fault must be a native procedural math write, not a missing fixture dependency")


if __name__ == "__main__":
    native_child() if "--native-child" in sys.argv else unittest.main()
