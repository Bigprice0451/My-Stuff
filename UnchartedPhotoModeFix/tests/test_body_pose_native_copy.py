"""Exact full-pose copy and runtime allowlist checks; no running-game access."""
import ctypes as ct
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "PoseLibrary"))
import native_pose_format as fmt


def native_child():
    sys.path.insert(0, str(ROOT / "analysis-libs"))
    import pefile
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    from read_native_pose_state import GAME, GAME_SHA256
    with GAME.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != GAME_SHA256:
            raise ValueError("Unsupported executable")
    pe = pefile.PE(str(GAME), fast_load=True)
    code = pe.get_data(0x217B310, 0xB6)
    if hashlib.sha256(code).hexdigest() != "06031fc8fa7148423f8855996e904fb4c750701ebf2ebde14ecf0cdc67aaffab":
        raise ValueError("Native full-copy routine changed")
    instructions = list(Cs(CS_ARCH_X86, CS_MODE_64).disasm(code, 0x217B310))
    if any(i.mnemonic == "call" or "rip" in i.op_str for i in instructions):
        raise ValueError("Full-copy routine is no longer a self-contained leaf")
    kernel = ct.WinDLL("kernel32", use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.c_ulong]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong]
    allocation = kernel.VirtualAlloc(None, len(code), 0x3000, 4)
    if not allocation:
        raise OSError("Cannot allocate isolated leaf fixture")
    try:
        ct.memmove(allocation, code, len(code))
        old = ct.c_ulong()
        if not kernel.VirtualProtect(allocation, len(code), 0x20, ct.byref(old)):
            raise OSError("Cannot make isolated fixture executable")
        kernel.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
        kernel.FlushInstructionCache(ct.c_void_p(-1), allocation, len(code))
        copy = ct.CFUNCTYPE(ct.c_void_p, ct.c_void_p, ct.c_void_p, ct.c_void_p, ct.c_void_p)(allocation)
        skeleton = fmt.load_skeleton()
        native = b"".join(struct.pack("<12f", *joint) for joint in skeleton.binds)
        floats = struct.pack("<16f", *range(16))
        source_floats = ct.create_string_buffer(floats)
        for group in (skeleton.groups[0], skeleton.groups[2]):
            source = ct.create_string_buffer(native)
            source_before = source.raw
            output = ct.create_string_buffer(group.joint_count * 48 + 32)
            controls = ct.create_string_buffer(16 * 4 + 32)
            segment = ct.create_string_buffer(32)
            struct.pack_into("<H", segment, 0x12, group.joint_count)
            struct.pack_into("<H", segment, 0x16, 13)  # rounded procedural-float count
            metadata = ct.create_string_buffer(struct.pack("<HHBBHH", group.joint_count, 0, 1, 0, group.joint_start, 0))
            context = ct.create_string_buffer(128)
            for offset, value in ((0x38, ct.addressof(segment)), (0x40, ct.addressof(metadata)),
                                  (0x50, ct.addressof(output)), (0x60, ct.addressof(controls))):
                struct.pack_into("<Q", context, offset, value)
            result = ct.c_uint(999)
            returned = copy(ct.byref(result), context, source, source_floats)
            expected = native[group.joint_start*48:(group.joint_start+group.joint_count)*48]
            if returned != ct.addressof(result) or result.value or output.raw[:len(expected)] != expected:
                raise AssertionError("Native segment input copy/return differs")
            if controls.raw[:64] != floats or any(output.raw[len(expected):]) or any(controls.raw[64:]):
                raise AssertionError("Procedural float copy or output bounds differ")
            if source.raw != source_before or source_floats.raw[:64] != floats:
                raise AssertionError("Full-copy routine mutated its source")
        print(json.dumps({"segments": [0, 2], "procedural_floats_preserved": True, "sources_unchanged": True}))
    finally:
        kernel.VirtualFree(allocation, 0, 0x8000)


class NativeBodyCopyTests(unittest.TestCase):
    def test_native_decoder_ignores_owned_marker_and_epoch_fields(self):
        sys.path.insert(0, str(ROOT / "analysis-libs"))
        import pefile
        from capstone import Cs, CS_ARCH_X86, CS_MODE_64, CS_OP_MEM, CS_OP_REG
        from capstone.x86_const import X86_REG_R12
        from read_native_pose_state import GAME
        pe = pefile.PE(str(GAME), fast_load=True)
        decoder = Cs(CS_ARCH_X86, CS_MODE_64)
        decoder.detail = True
        self.assertEqual(struct.unpack("<I", pe.get_data(0x1ABB178, 4))[0], 0x1AB9A53)
        begin = pe.get_data(0x1AB9A53, 0x1AB9B97 - 0x1AB9A53)
        evaluate = pe.get_data(0x1ABA48B, 0x1ABA4F9 - 0x1ABA48B)
        self.assertEqual(hashlib.sha256(begin).hexdigest(), "890a509f97029c7c33ad529ab14fd2ad7e973104e592443865db3cb46c340ab4")
        self.assertEqual(hashlib.sha256(evaluate).hexdigest(), "dfbefaa35f4d3205b955522fc318669120781e2aaf7e15fb9ed6bf0bfce2810e")
        for instruction in decoder.disasm(begin, 0x1AB9A53):
            self.assertNotEqual(instruction.mnemonic, "call")
            for operand in instruction.operands:
                self.assertFalse((operand.type == CS_OP_REG and operand.reg == X86_REG_R12) or
                                 (operand.type == CS_OP_MEM and operand.mem.base == X86_REG_R12),
                                 "BeginSegment never reads/passes the command pointer or word1")
        command_fields = set()
        for instruction in decoder.disasm(evaluate, 0x1ABA48B):
            for operand in instruction.operands:
                if operand.type == CS_OP_MEM and operand.mem.base == X86_REG_R12:
                    command_fields.add(operand.mem.disp)
        self.assertEqual(command_fields, {4, 8, 16, 24, 32})
        common_reads = []
        for instruction in decoder.disasm(pe.get_data(0x1AB9A20, 0x33), 0x1AB9A20):
            if instruction.mnemonic.startswith("prefetch"):
                continue  # cache hint does not interpret any stored field
            for operand in instruction.operands:
                if operand.type == CS_OP_MEM and operand.mem.base == X86_REG_R12:
                    common_reads.append((operand.mem.disp, operand.size))
        self.assertEqual(common_reads, [(0, 2), (2, 2)])

    def test_runtime_mask_is_exact_original_rig_anatomical_allowlist(self):
        skeleton = fmt.load_skeleton()
        pose = fmt.serialize_pose(skeleton, {name: skeleton.nodes[name].bind for name in fmt.BODY_NAMES})
        text = (ROOT / "UnchartedPhotoModeFix/src/body_pose_data.hpp").read_text()
        initializer = re.search(r"allowed_body_mask\s*\{([^}]+)\}", text).group(1)
        values = [int(token.strip(), 0) for token in initializer.split(",") if token.strip()]
        self.assertEqual(bytes(values + [0] * (128 - len(values))), pose.masks)
        self.assertEqual(len(pose.selected_nodes), 70)

    @unittest.skipUnless(sys.platform == "win32", "Exact Windows x64 native fixture")
    def test_original_native_full_copy_leaf(self):
        result = subprocess.run([sys.executable, "-B", str(Path(__file__).resolve()), "--native-child"],
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(json.loads(result.stdout)["segments"], [0, 2])


if __name__ == "__main__":
    native_child() if "--native-child" in sys.argv else unittest.main()
