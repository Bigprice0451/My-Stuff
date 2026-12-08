#!/usr/bin/env python3
"""Read-only verifier for the exact supported u4.exe 1.4.21058.0 layout."""

from __future__ import annotations

import argparse
import hashlib
import struct
from pathlib import Path

EXPECTED_SHA256 = "023eaf8fa969148266149a48bada2b3830c43c267f1850c4d397ded1b1885c80"

GUARDS = {
    # Environmental and character shadow publication sites.
    0x1579113: "c4e1fa2cc285c074178bc0",
    0x15791D4: "b8001000003bc8c5f857c00f42c1448bf0",
    0x157967C: "0f4dc8458d0c1c48894d98438d1411",
    0x157963E: "448b0517c7f301",
    0x1579666: "448945a8",
    0x157968B: "413bd0770b8bc2483bc1",
    0x1952934: "4d8bc4498bd4e821eacaff",
    0x13FFD8: "c4e1fa2cc0418986bc140100",
    # Native ultrawide frame/aspect/frustum entry points and ownership calls.
    0x151F7E0: "488bc4574881ecb0000000c5f82970c8",
    0x16BEDB0: "40534883ec30488bda4585c0745e",
    0x16454D0: "48895c2408574883ec60488bfa",
    0x16BC24D: "e85e2b0000c5f828d8",
    0x1520238: "488b8424c8000000488987dc100100",
    0x13F472: "498b96b0080100488d8c2410010000e8",
    # NGX wrappers and renderer refresh used for native-resolution input.
    0x20D7680: "48895c2408488974241048897c2418",
    0x20D7960: "48895c2408488974241048897c2418",
    0x20D8270: "48895c240848896c24104889742418",
    0x151FCD9: "4183fa07754c8b87b414010083fd0741ba06000000418bca410f44cd",
    0x151FCFF: "443983b0140100410f45ca453bcf",
}

DATA_RVAS = (0x36A2140, 0x3653AD8, 0x3E35580, 0x3E35568, 0x3E35584, 0x6532F10, 0x6532F08,
             0x6A41238, 0x6A41240)


class PeImage:
    def __init__(self, data: bytes):
        self.data = data
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe : pe + 4] != b"PE\0\0":
            raise ValueError("not a PE image")
        section_count = struct.unpack_from("<H", data, pe + 6)[0]
        optional_size = struct.unpack_from("<H", data, pe + 20)[0]
        optional = pe + 24
        if struct.unpack_from("<H", data, optional)[0] != 0x20B:
            raise ValueError("not a PE32+ image")
        self.image_size = struct.unpack_from("<I", data, optional + 56)[0]
        section_table = optional + optional_size
        self.sections = []
        for index in range(section_count):
            entry = section_table + index * 40
            name = data[entry : entry + 8].rstrip(b"\0").decode("ascii", "replace")
            virtual_size, virtual_address, raw_size, raw_offset = struct.unpack_from("<IIII", data, entry + 8)
            characteristics = struct.unpack_from("<I", data, entry + 36)[0]
            self.sections.append((name, virtual_address, max(virtual_size, raw_size), raw_offset, raw_size,
                                  characteristics))

    def offset(self, rva: int, length: int = 1) -> int:
        for _, address, span, raw, raw_size, _ in self.sections:
            if address <= rva and rva + length <= address + span and rva - address + length <= raw_size:
                return raw + rva - address
        raise ValueError(f"RVA 0x{rva:X} is not file-backed")

    def section(self, rva: int):
        for section in self.sections:
            if section[1] <= rva < section[1] + section[2]:
                return section
        raise ValueError(f"RVA 0x{rva:X} is outside the image")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True, type=Path)
    args = parser.parse_args()
    data = args.exe.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if digest != EXPECTED_SHA256:
        raise SystemExit(f"unsupported u4.exe SHA-256: {digest}")
    image = PeImage(data)
    # Prove what the native instructions actually reference. Merely checking
    # that a guessed address is writable accepted the export table in 1.0.17.
    for instruction, prefix, target in ((0x15DECE0, b'\x48\x8b\x35', 0x36A2140),
                                        (0x15DF028, b'\x4c\x8d\x0d', 0x3653AD8)):
        at = image.offset(instruction, 7)
        if data[at:at+3] != prefix or instruction+7+struct.unpack_from('<i',data,at+3)[0] != target:
            raise SystemExit(f'NGX object reference mismatch at RVA 0x{instruction:X}')
    for rva, expected_hex in GUARDS.items():
        expected = bytes.fromhex(expected_hex)
        actual = data[image.offset(rva, len(expected)) : image.offset(rva, len(expected)) + len(expected)]
        if actual != expected:
            raise SystemExit(f"guard mismatch at RVA 0x{rva:X}: {actual.hex()}")
    for rva in DATA_RVAS:
        section = image.section(rva)
        if not section[5] & 0x80000000:
            raise SystemExit(f"data RVA 0x{rva:X} is not in a writable PE section")
    print(f"u4.exe layout verified: {len(GUARDS)} code guards, {len(DATA_RVAS)} writable data RVAs")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
