"""Execute the allowlisted native cloth-history reset in this test process only.

No process attachment, game input, DLL loading, or installed-file writes occur.
The native helper is copied into private memory. Its sole external call, memset,
is redirected to ctypes.memset; the remainder is the original executable code.
This verifies reset semantics, not the full cloth solver or live appearance.
"""

from __future__ import annotations

import argparse
import ctypes as ct
import hashlib
import json
from pathlib import Path
import struct

import pefile


EXE_SHA256 = "D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A"
RESET_RVA = 0x20D16C0
RESET_END = 0x20D17A4
MEMSET_RVA = 0x24ECF80
CONSTANT_RVA = 0x28805D0


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    digest = hashlib.file_digest(args.executable.open("rb"), "sha256").hexdigest().upper()
    if digest != EXE_SHA256:
        raise SystemExit("Unsupported executable; no native code was executed.")
    pe = pefile.PE(str(args.executable), fast_load=True)
    native = pe.get_data(RESET_RVA, RESET_END - RESET_RVA)
    if native[:10] != bytes.fromhex("48 89 5c 24 08 57 48 83 ec 20"):
        raise SystemExit("Native reset prologue mismatch.")

    kernel = ct.WinDLL("kernel32", use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_uint32, ct.c_uint32]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_uint32, ct.POINTER(ct.c_uint32)]
    kernel.VirtualProtect.restype = ct.c_int
    kernel.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_uint32]
    kernel.VirtualFree.restype = ct.c_int
    kernel.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
    kernel.FlushInstructionCache.restype = ct.c_int
    image_size = CONSTANT_RVA + 0x1000
    image = kernel.VirtualAlloc(None, image_size, 0x3000, 0x04)
    if not image:
        raise ct.WinError(ct.get_last_error())

    memset_calls: list[int] = []
    memset_type = ct.WINFUNCTYPE(ct.c_void_p, ct.c_void_p, ct.c_int, ct.c_size_t)

    @memset_type
    def local_memset(destination: int, value: int, count: int) -> int:
        # Only the three small buffers supplied by this fixture are legal.
        if destination != velocity_address or value != 0 or count != expected_count * 16:
            raise AssertionError("Native reset requested an unexpected memory write")
        memset_calls.append(count)
        ct.memset(destination, value, count)
        return destination

    checks = 0
    cases = []

    def require(condition: bool, message: str) -> None:
        nonlocal checks
        checks += 1
        if not condition:
            raise AssertionError(message)

    try:
        ct.memmove(image + RESET_RVA, native, len(native))
        ct.memmove(image + CONSTANT_RVA, pe.get_data(CONSTANT_RVA, 16), 16)
        jump = b"\x48\xB8" + struct.pack("<Q", ct.cast(local_memset, ct.c_void_p).value) + b"\xFF\xE0"
        ct.memmove(image + MEMSET_RVA, jump, len(jump))
        old_protection = ct.c_uint32()
        if not kernel.VirtualProtect(image, image_size, 0x20, ct.byref(old_protection)):
            raise ct.WinError(ct.get_last_error())
        require(bool(kernel.FlushInstructionCache(ct.c_void_p(-1), image, image_size)), "instruction cache flush")
        invoke = ct.WINFUNCTYPE(None, ct.c_void_p, ct.c_void_p)(image + RESET_RVA)

        for expected_count, preserve_external_force, alias in [(0, False, False), (1, True, False), (3, False, True)]:
            cloth = ct.create_string_buffer(bytes([0xA5]) * 0x600, 0x600)
            config = ct.create_string_buffer(0x60)
            counts = ct.create_string_buffer(0x30)
            velocities = ct.create_string_buffer(bytes([0xA5]) * 80, 80)
            velocity_address = ct.addressof(velocities) + 16
            struct.pack_into("<Q", cloth, 0x148, velocity_address)
            struct.pack_into("<Q", cloth, 0x1D0, ct.addressof(config))
            struct.pack_into("<Q", config, 0x58, ct.addressof(counts))
            struct.pack_into("<H", counts, 0x26, expected_count)
            cloth[0x553] = int(preserve_external_force)
            # This pending flag belongs to RunJob, not this helper.
            cloth[0x550] = 1
            transform_bytes = struct.pack("<16f", *[float(i + 1) for i in range(16)])
            transform = ct.create_string_buffer(transform_bytes, 64)
            ct.memmove(ct.addressof(cloth), transform_bytes, 64)
            before = bytes(cloth)
            invoke(ct.addressof(cloth), ct.addressof(cloth) if alias else ct.addressof(transform))
            after = bytes(cloth)
            require(after[:64] == transform_bytes, "current object transform copied")
            require(after[64:128] == transform_bytes, "previous object transform equals current")
            require(bytes(velocities)[16:16 + expected_count * 16] == bytes(expected_count * 16), "velocity reset")
            require(bytes(velocities)[:16] == bytes([0xA5]) * 16, "leading velocity canary")
            require(bytes(velocities)[16 + expected_count * 16:] == bytes([0xA5]) * (64 - expected_count * 16), "trailing velocity canary")
            require(after[0x1E0:0x1F4] == bytes(20), "motion accumulators cleared")
            require(after[0x100:0x110] == bytes(16), "translation motion cleared")
            require(after[0x110:0x120] == pe.get_data(CONSTANT_RVA, 16), "rotation motion initialized")
            require(after[0x552] == 1, "this-run reset flag set")
            require(after[0x550] == 1, "pending reset remains until native positive RunJob completion")
            require(struct.unpack_from("<Q", after, 0x4D8)[0] == 1, "reset generation history initialized")
            require(after[0x598:0x59C] == bytes(4), "additional motion accumulator cleared")
            expected_force = before[0xC0:0xD0] if preserve_external_force else bytes(16)
            require(after[0xC0:0xD0] == expected_force, "native external-force preservation branch")
            writable = [(0, 128), (0xC0, 0xD0), (0x100, 0x120), (0x1E0, 0x1F4), (0x4D8, 0x4E0), (0x552, 0x553), (0x598, 0x59C)]
            require(all(a == b or any(start <= i < end for start, end in writable) for i, (a, b) in enumerate(zip(before, after))), "all unrelated cloth bytes preserved")
            cases.append({"particle_count": expected_count, "preserve_external_force": preserve_external_force, "current_transform_alias": alias})
        require(memset_calls == [0, 16, 48], "one exact native memset per invocation")
    finally:
        kernel.VirtualFree(image, 0, 0x8000)
        pe.close()

    report = {"test": "isolated native cloth reset helper", "executable_sha256": digest,
              "native_rva": hex(RESET_RVA), "native_code_sha256": hashlib.sha256(native).hexdigest(),
              "checks": checks, "cases": cases, "live_game_validation": False, "status": "passed"}
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
