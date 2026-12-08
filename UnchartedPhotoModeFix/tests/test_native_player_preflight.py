"""Original query-wrapper ABI and stationary-overlap flags, in a private process.

No game process is opened. Physics and navigation backends are recorder stubs;
this proves the native wrapper's argument/result semantics, not scene clearance.
"""
import ctypes as ct
import json
import struct
import subprocess
import sys
import unittest
from test_native_player_placement import executable


def child():
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP
    pe = executable()
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    decoder.detail = True
    base = pe.OPTIONAL_HEADER.ImageBase
    payload = bytearray(0x8000)
    functions = {0x1F23E50: (0x1F24022, 0), 0x1E08740: (0x1E087CE, 0x400),
                 0x1DB46A0: (0x1DB472A, 0x600)}
    calls = {0x1EC6830: 0x1000, 0x1EC4E90: 0x1020, 0x1F23050: 0x1040,
             0x24EAB30: 0x1060, 0x1E07E40: 0x1080, 0x1BC1500: 0x10A0}
    constants, next_constant = {}, 0x4000
    for rva, (end, at) in functions.items():
        code = bytearray(pe.get_data(rva, end-rva))
        for ins in decoder.disasm(code, base+rva):
            relative, target_next = ins.address-base-rva, at+ins.address-base-rva+ins.size
            for operand in ins.operands:
                if operand.type == X86_OP_MEM and operand.mem.base == X86_REG_RIP:
                    target = ins.address+ins.size+operand.mem.disp-base
                    if target not in constants:
                        constants[target] = next_constant
                        payload[next_constant:next_constant+32] = pe.get_data(target, 32)
                        next_constant += 32
                    struct.pack_into('<i', code, relative+ins.disp_offset, constants[target]-target_next)
            if ins.mnemonic == 'call' and ins.operands[0].type == X86_OP_IMM:
                target = ins.operands[0].imm-base
                if target not in calls or ins.size != 5:
                    raise ValueError(f'Unreviewed external native call {target:X}')
                struct.pack_into('<i', code, relative+1, calls[target]-target_next)
        payload[at:at+len(code)] = code
    kernel = ct.WinDLL('kernel32', use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.c_ulong]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong]
    kernel.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
    records = []
    sphere_type = ct.CFUNCTYPE(ct.c_int, ct.c_void_p, ct.c_void_p, ct.c_float, ct.c_uint32,
                              ct.c_void_p, ct.c_void_p, ct.c_uint16)

    @sphere_type
    def sphere(start, end, radius, maximum, result, filter_pointer, flags):
        records.append(dict(start=struct.unpack('<4f', ct.string_at(start, 16)),
                            end=struct.unpack('<4f', ct.string_at(end, 16)), radius=radius,
                            maximum=maximum, filter=filter_pointer, flags=flags))
        return 0  # Native no-hit result, deliberately not a fake geometry pass.

    @ct.CFUNCTYPE(ct.c_int, ct.c_void_p, ct.c_void_p)
    def nav(mesh, query):
        records.append(dict(nav_start=struct.unpack('<4f', ct.string_at(query+0x20, 16))))
        for offset in (0x70, 0x90, 0xA0, 0xB0):
            ct.memmove(query+offset, struct.pack('<4f', 1, 2, 3, 0), 16)
        return 3

    @ct.CFUNCTYPE(ct.c_int, ct.c_void_p, ct.c_void_p, ct.c_uint64, ct.c_void_p, ct.c_void_p, ct.c_uint16)
    def ray(start, end, unused, result, filter_pointer, flags):
        records.append(dict(ray_flags=flags, filter=filter_pointer))
        ct.memset(result, 0, 48)
        ct.memmove(result, struct.pack('<4f', 0, 1, 0, 0), 16)
        ct.memmove(result+0x20, struct.pack('<f', .25), 4)
        return 1

    @ct.CFUNCTYPE(None, ct.c_void_p, ct.c_void_p)
    def convert_hit(output, source):
        ct.memset(output, 0, 32)

    actor, owner_node = ct.create_string_buffer(0x200), ct.create_string_buffer(0x20)
    component, vtable = ct.create_string_buffer(0x20), ct.create_string_buffer(0xC0)
    ct.memmove(ct.addressof(actor)+0xBC, struct.pack('<I', 49), 4)
    ct.memmove(ct.addressof(owner_node)+8, struct.pack('<Q', ct.addressof(actor)), 8)

    @ct.CFUNCTYPE(None, ct.c_void_p, ct.c_void_p)
    def owner_handle(component_pointer, destination):
        assert component_pointer == ct.addressof(component)
        ct.memmove(destination, struct.pack('<QII', ct.addressof(owner_node), 49, 0), 16)

    @ct.CFUNCTYPE(ct.c_uint32, ct.c_void_p)
    def self_exclusion(actor_pointer):
        assert actor_pointer == ct.addressof(actor)
        return 55

    ct.memmove(component, struct.pack('<Q', ct.addressof(vtable)), 8)
    ct.memmove(ct.addressof(vtable)+0xB8, struct.pack('<Q', ct.cast(owner_handle, ct.c_void_p).value), 8)

    # All callbacks remain alive through the native calls below. The complete
    # original wrapper computes the floor point from the ray's returned fraction.
    for target, callback in ((0x1000, sphere), (0x1020, ray), (0x1040, convert_hit),
                             (0x1080, nav), (0x10A0, self_exclusion)):
        address = ct.cast(callback, ct.c_void_p).value
        payload[target:target+12] = b'\x48\xB8'+struct.pack('<Q', address)+b'\xFF\xE0'
    payload[0x1060] = 0xC3
    allocation = kernel.VirtualAlloc(None, len(payload), 0x3000, 4)
    if not allocation:
        raise OSError('Cannot allocate private native preflight fixture')
    try:
        ct.memmove(allocation, bytes(payload), len(payload))
        old = ct.c_ulong()
        if not kernel.VirtualProtect(allocation, len(payload), 0x20, ct.byref(old)):
            raise OSError('Cannot protect private native preflight fixture')
        kernel.FlushInstructionCache(ct.c_void_p(-1), allocation, len(payload))
        query = ct.CFUNCTYPE(ct.c_float, ct.c_void_p, ct.c_void_p, ct.c_float,
                            ct.c_void_p, ct.c_void_p)(allocation)
        filter_buffer, collision = ct.create_string_buffer(32), ct.create_string_buffer(bytes([0xA5])*80)
        native_filter = ct.CFUNCTYPE(None, ct.c_void_p, ct.c_void_p, ct.c_void_p)(allocation+0x600)
        actor_before = actor.raw
        native_filter(component, filter_buffer, None)
        assert struct.unpack_from('<QQI', filter_buffer.raw) == (0xBB40C000A, 0x400, 55)
        assert struct.unpack_from('<Q', filter_buffer.raw, 0x18) == (0,)
        # Native stack padding +14..17 is intentionally not initialized/read.
        expected_actor = bytearray(actor_before)
        expected_actor[0x72] = 1  # The native validated-handle bookkeeping mark.
        assert actor.raw == bytes(expected_actor)
        start = ct.create_string_buffer(struct.pack('<4f', 1, 2, 3, 0))
        for delta in ((0, 0, 0, 0), (0, -1, 0, 0), (.2, 0, 0, 0)):
            displacement = ct.create_string_buffer(struct.pack('<4f', *delta))
            assert query(start, displacement, .25, collision, filter_buffer) == -1
            assert collision.raw[:80] == bytes([0xA5])*80
            record = records[-1]
            assert record['flags'] == (0x30 if delta == (0, 0, 0, 0) else 0x20)
            assert record['filter'] == ct.addressof(filter_buffer) and record['maximum'] == 1
            assert all(abs(actual-(source+change)) < 1e-6 for actual, source, change
                       in zip(record['end'], (1, 2, 3, 0), delta))
        displacement = ct.create_string_buffer(struct.pack('<4f', 0, -2, 0, 0))
        assert query(start, displacement, 0, collision, filter_buffer) == .25
        assert records[-1] == dict(ray_flags=0x20, filter=ct.addressof(filter_buffer))
        assert struct.unpack_from('<4f', collision, 0) == (0, 1, 0, 0)
        assert struct.unpack_from('<4f', collision, 0x10) == (1, 1.5, 3, 0)
        assert struct.unpack_from('<f', collision, 0x28)[0] == .25
        nav_query, mesh = ct.create_string_buffer(0xD0), ct.create_string_buffer(0x100)
        ct.memmove(ct.addressof(mesh)+0x50, struct.pack('<4f', 10, 20, 30, 0), 16)
        ct.memmove(ct.addressof(nav_query)+0x20, struct.pack('<4f', 11, 22, 33, 0), 16)
        wrapper = ct.CFUNCTYPE(ct.c_int, ct.c_void_p, ct.c_void_p)(allocation+0x400)
        assert wrapper(mesh, nav_query) == 3
        assert records[-1]['nav_start'] == (1, 2, 3, 0)
        for offset in (0x20, 0x70, 0x90, 0xA0, 0xB0):
            assert struct.unpack_from('<4f', nav_query, offset) == (11, 22, 33, 0)
        print(json.dumps(dict(stationary_flags=48, moving_flags=32, miss_preserved=True,
                              ray_ground_point_exact=True, nav_world_coordinates_restored=True,
                              backend_geometry_tested=False)))
    finally:
        kernel.VirtualFree(allocation, 0, 0x8000)


class NativePreflightTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'win32', 'Windows native fixture')
    def test_original_sphere_and_navigation_wrappers(self):
        result = subprocess.run([sys.executable, '-B', __file__, '--child'], capture_output=True,
                                text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report['stationary_flags'], 0x30)
        self.assertTrue(report['miss_preserved'])
        self.assertFalse(report['backend_geometry_tested'])


if __name__ == '__main__':
    if '--child' in sys.argv:
        child()
    else:
        unittest.main()
