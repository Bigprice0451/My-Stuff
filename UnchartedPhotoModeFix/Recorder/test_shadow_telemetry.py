import struct
import unittest
from shadow_telemetry import native_descriptors, ShadowTelemetry, sample_shadow_evidence


class Memory:
    def __init__(self):
        self.blocks = {}
        self.reads = 0
    def put(self, address, value):
        self.blocks[address] = value
    def read(self, address, size):
        self.reads += 1
        for base, value in self.blocks.items():
            if base <= address and address+size <= base+len(value):
                return value[address-base:address-base+size]
        raise OSError('Unmapped fixture memory')


class ShadowTests(unittest.TestCase):
    def native(self):
        m = Memory()
        m.put(0x64df67c, struct.pack('<I', 4096))
        m.put(0x34b5d5c, struct.pack('<I', 25165824))
        m.put(0x64df5f8, struct.pack('<4Q', 0x10000, 0, 0, 0))
        m.put(0x10030, struct.pack('<Q', 0x20000))
        header = bytearray(0x38)
        struct.pack_into('<I', header, 0, 1)
        struct.pack_into('<Q', header, 0x18, 0x30000)
        m.put(0x20000, header)
        entry = bytearray(0x40)
        struct.pack_into('<8I', entry, 0, 255, 1, 30, 4096, 4096, 1, 1, 41)
        m.put(0x30000, entry)
        return m

    def test_native_dimensions_and_budget_are_evidence_not_inferred(self):
        m = self.native()
        result = native_descriptors(m.read, 0)
        self.assertEqual(result['descriptors'][0]['width'], 4096)
        self.assertEqual(result['previous_pool_chunk_bytes'], 24*1024*1024)
        self.assertLess(result['bytes_read'], 1024)
        self.assertLess(m.reads, 20)

    def test_cycles_and_oversized_counts_refused(self):
        for cyclic in (True, False):
            m = self.native()
            if cyclic:
                struct.pack_into('<Q', m.blocks[0x20000], 0x30, 0x20000)
            else:
                struct.pack_into('<I', m.blocks[0x20000], 0, 0xffffffff)
            with self.assertRaises(ValueError):
                native_descriptors(m.read, 0)
            self.assertLess(m.reads, 20)

    def test_owner_change_is_not_replayed_as_success(self):
        m = self.native()
        calls = 0
        def read(address, size):
            nonlocal calls
            if address == 0x10030:
                calls += 1
                if calls > 1:
                    return struct.pack('<Q', 0)
            return m.read(address, size)
        with self.assertRaisesRegex(ValueError, 'table changed'):
            native_descriptors(read, 0)

    def resources(self, sequence=2):
        m = Memory()
        header = bytearray(64)
        struct.pack_into('<Q6I2Q', header, 0, 0x3157444853484343, 1, 64, 64, 512, 7, 0, 1, 0)
        data = bytearray(512*64)
        struct.pack_into('<4Q8I', data, 0, sequence, 0x10000, 0x20000, 50, 2048, 2048, 40, 1, 1, 1, 1, 0)
        m.put(0x80000, header+data)
        observer = ShadowTelemetry.__new__(ShadowTelemetry)
        observer.read, observer.address = m.read, 0x80000
        return observer, m

    def test_real_resource_rows_separate_from_native_requests(self):
        observer, m = self.resources()
        row = observer.sample()
        self.assertTrue(row['hooks_ready'] and row['environmental_enabled'] and row['character_enabled'])
        self.assertEqual(row['depth_resources'][0]['width'], 2048)
        self.assertEqual(m.reads, 3)

    def test_racing_rows_not_reported_as_valid(self):
        observer, _ = self.resources(sequence=3)
        row = observer.sample()
        self.assertEqual(row['status'], 'partial')
        self.assertEqual(row['depth_resources'], [])
        self.assertEqual(row['racing_rows'], 1)

    def test_unknown_layout_refused(self):
        observer, m = self.resources()
        struct.pack_into('<I', m.blocks[0x80000], 8, 99)
        with self.assertRaisesRegex(ValueError, 'Unsupported'):
            observer.sample()

    def test_cascade_activation_and_binding_evidence(self):
        observer, m = self.resources()
        struct.pack_into('<I', m.blocks[0x80000], 24, 127)
        struct.pack_into('<2Q', m.blocks[0x80000], 48, 137, 2)
        cascade = observer.sample()['cascade_control']
        self.assertTrue(cascade['resolve_ready'] and cascade['penumbra_ready'] and cascade['range_ready'])
        self.assertEqual(cascade['recorded_replacement_bindings'], 137)
        self.assertEqual(cascade['pipeline_failures'], 2)

    def test_old_addon_does_not_claim_cascade_support(self):
        observer, _ = self.resources()
        self.assertEqual(observer.sample()['cascade_control']['status'], 'unavailable')

    def test_unavailable_native_read_retains_other_evidence(self):
        observer, _ = self.resources()
        def missing(_address, _size):
            raise OSError('Loading')
        row = sample_shadow_evidence(missing, 0, observer)
        self.assertEqual(row['native']['status'], 'unavailable')
        self.assertEqual(row['resources']['status'], 'observed')


if __name__ == '__main__':
    unittest.main()
