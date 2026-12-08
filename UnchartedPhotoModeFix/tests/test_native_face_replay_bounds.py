"""Pass hash-pinned, original sampled inputs to the real C++ replay validator.

The reference was obtained with original engine code in an isolated fixture.
This test only reads that report, writes an owned temporary binary and launches
the test executable. It never opens the game or a DAZ process.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile

REFERENCE_SHA256 = "3dec208d2284a4dede8c443f28430ac8d4fb3d7071008a957a1c764d069abe50"
REFERENCE = Path(__file__).resolve().parents[2] / "Verification/cinematic-rewind-real-sampling-20260905/native-photo-expression-reference-inputs.json"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("validator", type=Path)
    args = parser.parse_args()
    raw = REFERENCE.read_bytes()
    if hashlib.sha256(raw).hexdigest() != REFERENCE_SHA256:
        raise ValueError("Original native frame reference changed")
    report = json.loads(raw)
    if report["frame_count"] != 10 or not report["repeated_frames_byte_exact"] or not report["invalid_inputs_use_original_bind"]:
        raise ValueError("Native frame reference provenance changed")
    samples = {}
    for sample in report["reference_samples"]:
        frame = int(sample["frame"])
        if frame != sample["frame"] or not 0 <= frame < 10:
            raise ValueError("Invalid native frame index")
        joints = sample["joint_params_sqt"]
        if len(joints) != 430 or any(len(joint) != 12 for joint in joints):
            raise ValueError("Native direct-input shape changed")
        data = struct.pack("<5160f", *(value for joint in joints for value in joint))
        if frame in samples and samples[frame] != data:
            raise ValueError("Repeated native frame differs")
        samples[frame] = data
    if set(samples) != set(range(10)):
        raise ValueError("Incomplete native frame inventory")
    with tempfile.TemporaryDirectory(prefix="native-face-replay-") as directory:
        path = Path(directory)/"original-native-inputs.bin"
        path.write_bytes(struct.pack("<II", 0x3152464E, 10)+b"".join(samples[frame] for frame in range(10)))
        subprocess.run([str(args.validator.resolve()), str(path)], check=True)


if __name__ == "__main__":
    main()
