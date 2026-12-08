"""Prepare a guarded MinHook 1.3.4 trampoline compatibility copy for this build.

The upstream decoder rejects AVX even when the five-byte patch span is already
complete. Skip that unnecessary next-instruction decode. No instruction that
will be relocated is decoded differently. The vendored source and its license
remain untouched; the generated C file retains the complete original license.
"""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path

EXPECTED_SHA256 = "f13a169f803ff5a8e45c58ce668b4377a9878c0fc4452369b8a1325065186b2b"
OLD = """        copySize = HDE_DISASM((LPVOID)pOldInst, &hs);
        if (hs.flags & F_ERROR)
            return FALSE;
"""
NEW = """        // Local native-TAA compatibility: a complete patch span only needs
        // a jump back, so do not ask the legacy decoder to inspect following
        // instructions (which may use AVX). All copied instructions still use
        // the original decoder and error checks.
        memset(&hs, 0, sizeof(hs));
        copySize = 0;
        if (oldPos < sizeof(JMP_REL))
        {
            copySize = HDE_DISASM((LPVOID)pOldInst, &hs);
            if (hs.flags & F_ERROR)
                return FALSE;
        }
"""


def prepare(source: Path, output: Path) -> None:
    if source.resolve() == output.resolve() or (output.exists() and source.samefile(output)):
        raise ValueError("Output must not overwrite the vendored source")
    original = source.read_bytes()
    if hashlib.sha256(original).hexdigest() != EXPECTED_SHA256:
        raise ValueError("MinHook trampoline source hash changed; review before updating this adapter")
    text = original.decode("utf-8").replace("\r\n", "\n")
    if text.count(OLD) != 1:
        raise ValueError("Expected decoder block did not match exactly once")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(text.replace(OLD, NEW), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    prepare(args.source, args.output)
