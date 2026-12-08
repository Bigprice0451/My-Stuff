"""Offline binary fixtures for read_dump.py; never create or attach to a process."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from read_dump import analyze


BASE, RSP, THREAD = 0x140000000, 0x12340000, 42


def fixture(with_exception=True, context_size=256, architecture=9, context_flags=0x100003):
    count = 5 if with_exception else 4
    data = bytearray(32 + count * 12)
    directories = []

    def append(payload):
        offset = len(data)
        data.extend(payload)
        return offset

    def stream(kind, payload):
        directories.append((kind, len(payload), append(payload)))

    def context(rip):
        payload = bytearray(context_size)
        if context_size >= 256:
            struct.pack_into("<I", payload, 48, context_flags)
            struct.pack_into("<Q", payload, 152, RSP)
            struct.pack_into("<Q", payload, 248, rip)
        return append(payload)

    name = "C:\\test\\tll.exe".encode("utf-16-le")
    name_rva = append(struct.pack("<I", len(name)) + name)
    empty_string = append(struct.pack("<I", 0))
    stack = struct.pack("<4Q", BASE + 0x5678, 0, 0xABC, BASE + 0x6000)
    stack_rva = append(stack)
    code = b"\x48\x8b\x01\xc3" + b"\x90" * 28
    code_rva = append(code)
    # Deliberately different exception and thread-snapshot RIPs.
    thread_context = context(BASE + 0x7777)
    exception_context = context(BASE + 0x1234) if with_exception else None
    stream(7, struct.pack("<HHHBBIIIIIHHQQ", architecture, 6, 0, 8, 1,
                          10, 0, 22621, 2, empty_string, 0, 0, 0, 0) + bytes(8))
    module = struct.pack("<QIIII", BASE, 0x10000, 0, 0x12345678, name_rva) + bytes(84)
    stream(4, struct.pack("<I", 1) + module)
    thread = struct.pack("<IIIIQQIIII", THREAD, 0, 0, 0, 0, RSP, len(stack), stack_rva,
                         context_size, thread_context)
    stream(3, struct.pack("<I", 1) + thread)
    stream(5, struct.pack("<I", 2) + struct.pack("<QII", RSP, len(stack), stack_rva) +
           struct.pack("<QII", BASE + 0x1234, len(code), code_rva))
    if with_exception:
        record = struct.pack("<IIQQII15Q", 0xC0000005, 0, 0, BASE + 0x1234,
                             2, 0, 0, 0x20, *([0] * 13))
        stream(6, struct.pack("<II", THREAD, 0) + record +
               struct.pack("<II", context_size, exception_context))
    struct.pack_into("<6IQ", data, 0, 0x504D444D, 0xA793, count, 32, 0, 1700000000, 0x800)
    for index, entry in enumerate(directories):
        struct.pack_into("<III", data, 32 + index * 12, *entry)
    return bytes(data)


class DumpReaderTests(unittest.TestCase):
    def test_all_threads_includes_manual_snapshot_context_and_bounded_stack(self):
        report = self.analyze_fixture(fixture(with_exception=False), stack_bytes=16, all_threads=True)
        self.assertEqual(report["exceptions"], [])
        snapshot = report["thread_snapshots"][0]
        self.assertEqual(snapshot["context"]["registers"]["rip"], hex(BASE + 0x7777))
        self.assertEqual(snapshot["stack"]["bytes_examined"], 16)
        self.assertIn("no unwinding", snapshot["stack"]["method"])
        self.assertIn("unavailable", snapshot["instruction_bytes"])

    def test_all_threads_and_one_thread_are_mutually_exclusive(self):
        with self.assertRaisesRegex(ValueError, "Choose one thread"):
            self.analyze_fixture(fixture(), selected_thread=THREAD, all_threads=True)

    def analyze_fixture(self, payload, **options):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "synthetic.dmp"
            path.write_bytes(payload)
            return analyze(path, **options)

    def test_exception_context_is_distinct_from_thread_snapshot(self):
        report = self.analyze_fixture(fixture())
        fault = report["exceptions"][0]
        self.assertEqual(fault["instruction"]["rva"], "0x1234")
        self.assertEqual(report["thread_snapshots"][0]["instruction"]["rva"], "0x7777")
        self.assertEqual(fault["context"]["registers"]["rsp"], hex(RSP))
        self.assertEqual(fault["access_violation"], dict(operation="read", address="0x20"))
        self.assertEqual(report["header"]["flags"], "0x800")
        self.assertEqual(report["header"]["timestamp_utc"], "2023-11-14T22:13:20+00:00")

    def test_stack_candidates_are_labeled_and_bounded(self):
        report = self.analyze_fixture(fixture(), stack_bytes=16)
        stack = report["exceptions"][0]["stack"]
        self.assertEqual(stack["bytes_examined"], 16)
        self.assertEqual(len(stack["module_address_candidates"]), 1)
        self.assertEqual(stack["module_address_candidates"][0]["target"]["rva"], "0x5678")
        self.assertIn("no unwinding", stack["method"])

    def test_instruction_bytes_come_only_from_dump(self):
        report = self.analyze_fixture(fixture())
        self.assertTrue(report["exceptions"][0]["instruction_bytes"]["bytes"].startswith("48 8b 01 c3"))

    def test_no_exception_is_not_called_a_fault(self):
        report = self.analyze_fixture(fixture(with_exception=False), selected_thread=THREAD)
        self.assertEqual(report["exceptions"], [])
        self.assertIn("No exception stream", report["interpretation"][-1])
        self.assertIn("stack", report["thread_snapshots"][0])

    def test_truncated_register_context_is_not_zero_filled(self):
        report = self.analyze_fixture(fixture(context_size=128))
        self.assertIn("truncated", report["exceptions"][0]["context_error"])
        self.assertNotIn("instruction", report["exceptions"][0])

    def test_unrecorded_integer_registers_are_not_reported_as_valid(self):
        report = self.analyze_fixture(fixture(context_flags=0x100001))
        context = report["exceptions"][0]["context"]
        self.assertFalse(context["integer_registers_present"])
        self.assertEqual(set(context["registers"]), {"rip", "rsp"})

    def test_invalid_stream_bounds_fail(self):
        with self.assertRaisesRegex(ValueError, "outside file"):
            self.analyze_fixture(fixture()[:-12])

    def test_non_x64_dump_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "Only x64"):
            self.analyze_fixture(fixture(architecture=0))

    def test_missing_selected_thread_fails_clearly(self):
        with self.assertRaisesRegex(ValueError, "absent"):
            self.analyze_fixture(fixture(), selected_thread=900)


if __name__ == "__main__":
    unittest.main()
