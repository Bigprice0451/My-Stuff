"""Execute the real movement policy and Locator apply chain in a child process.

The fixture never opens a game process. The generic policy uses an unobstructed
collision stub. The actual teleport policy uses explicit ray results and stubs
the engine's query lifetime and animation-AP maintenance services. This proves
native displacement transfer, owner resolution and moving-frame handling; it
does NOT prove request activation, AP blending, collision-world suitability or
live gameplay relocation. The teleport policy moves at zero time even though
the generic velocity-based policy does not.
"""

import ctypes as ct
import json
from pathlib import Path
import struct
import subprocess
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_native_player_placement import executable


FUNCTIONS = {
    0xC3D350: 0xC3D4B4,       # PlayerAnimMoveUpdate::UpdatePostAnim
    0x1DAEAD0: 0x1DAEC81,     # displacement -> velocity; zero dt clears it
    0x1DAF3A0: 0x1DAF552,     # velocity -> displacement and native apply
    0x1DAF0D0: 0x1DAF1DC,     # movement owner's rotation
    0x1DAEF00: 0x1DAEFF0,     # collision center -> owner's root Locator
    0x1DAF010: 0x1DAF0C6,     # movement owner's rotation setter
    0x14E240: 0x14E30A,       # native Locator world position
    0x1781E0: 0x1782A0,       # native Locator world quaternion
    0x1686120: 0x16861DB,     # native Locator world position setter
    0x16861E0: 0x16862A5,     # native Locator world quaternion setter
}


def native_child(teleport_policy=False):
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP

    pe = executable()  # complete supported executable SHA256 guard
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    decoder.detail = True
    base = pe.OPTIONAL_HEADER.ImageBase
    payload = bytearray(0x10000)
    offsets = {rva: index*0x400 for index, rva in enumerate(FUNCTIONS)}
    functions = dict(FUNCTIONS)
    if teleport_policy:
        functions[0xC3EBB0] = 0xC3F40E
        offsets[0xC3EBB0] = 0x5000
    dt_offset, publish_count, frame_table = 0xE000, 0xE010, 0xE020
    get_dt, collision, publish, trap = 0x4000, 0x4100, 0x4200, 0x4300
    stubs = {0x1897030: get_dt, 0x1DB3C90: collision,
             0x1DB0960: trap, 0x22053E0: trap}
    query_ctor, query_kick, query_result = 0x6000, 0x6100, 0x6200
    get_ap, set_ap, query_destroy = 0x6300, 0x6400, 0x6500
    query_ctor_pointer, hit_fraction, hit_normal = 0xE028, 0xE040, 0xE044
    query_vertices, query_filter, query_vtable, ap_locator = 0xE100, 0xE200, 0xE280, 0xE300
    if teleport_policy:
        stubs.update({0x1ECBD20: query_result, 0x189F1A0: get_ap,
                      0x189F410: set_ap, 0x1DA5AA0: query_destroy,
                      0x24EAB30: query_destroy})
    constants = {}
    next_constant = 0x8000

    writable_constant = 0xE400
    for rva, end in functions.items():
        code = bytearray(pe.get_data(rva, end-rva))
        for instruction in decoder.disasm(code, base+rva):
            relative = instruction.address-(base+rva)
            relocated_next = offsets[rva]+relative+instruction.size
            for operand in instruction.operands:
                if operand.type == X86_OP_MEM and operand.mem.base == X86_REG_RIP:
                    target = instruction.address+instruction.size+operand.mem.disp-base
                    if target == 0x386FD00:
                        destination = frame_table
                    elif teleport_policy and target == 0:
                        # The original function forms frame-table addresses
                        # through an image-base register. Keep that arithmetic
                        # exact, pointing index zero to our private table.
                        destination = frame_table-0x386FD00
                    elif teleport_policy and target == 0x28EE300:
                        destination = query_ctor_pointer
                    else:
                        if target not in constants:
                            size = 1024 if target == 0x2BEA360 else 32
                            # The original policy stores diagnostic source/line
                            # globals. Give them isolated writable storage.
                            if 0x6C60000 <= target < 0x6C80000:
                                constants[target] = writable_constant
                                writable_constant += size
                            else:
                                constants[target] = next_constant
                                next_constant += size
                            start = constants[target]
                            payload[start:start+size] = pe.get_data(target, size)
                        destination = constants[target]
                    struct.pack_into('<i', code, relative+instruction.disp_offset,
                                     destination-relocated_next)
            if instruction.mnemonic == 'call' and instruction.operands[0].type == X86_OP_IMM:
                target = instruction.operands[0].imm-base
                destination = offsets.get(target, stubs.get(target))
                if destination is None:
                    raise ValueError(f'Unreviewed call {target:X} in {rva:X}')
                if instruction.size != 5 or instruction.bytes[0] != 0xE8:
                    raise ValueError('Native relative-call encoding changed')
                struct.pack_into('<i', code, relative+1, destination-relocated_next)
        payload[offsets[rva]:offsets[rva]+len(code)] = code
    if next_constant >= 0xE000:
        raise ValueError('Fixture constant region overflow')

    # GetDt reads only this fixture's explicit time, never an engine clock.
    payload[get_dt:get_dt+9] = b'\xF3\x0F\x10\x05'+struct.pack('<i', dt_offset-get_dt-8)+b'\xC3'
    # Fake unobstructed collision: out = fixture collision center + native delta.
    # Preserve volatile registers because the original compiler knows several
    # of its leaf callees' register use more precisely than the generic ABI.
    collision_code = bytes.fromhex('410f10000f5881000300000f1102488bc2c3')
    payload[collision:collision+len(collision_code)] = collision_code
    payload[publish:publish+7] = b'\xFF\x05'+struct.pack('<i', publish_count-publish-6)+b'\xC3'
    payload[trap:trap+2] = b'\x0F\x0B'
    if teleport_policy:
        ctor = bytearray()
        for destination, member in ((query_vertices, 0xD0), (query_filter, 0xD8)):
            ctor += b'\x48\x8D\x05'+struct.pack('<i', destination-query_ctor-len(ctor)-7)
            ctor += b'\x48\x89\x81'+struct.pack('<I', member)
        ctor += b'\x48\x8D\x05'+struct.pack('<i', query_vtable-query_ctor-len(ctor)-7)
        ctor += bytes.fromhex('488901c3')
        payload[query_ctor:query_ctor+len(ctor)] = ctor
        payload[query_kick] = payload[set_ap] = payload[query_destroy] = 0xC3
        result = bytearray(b'\xF3\x0F\x10\x05'+struct.pack('<i', hit_normal-query_result-8))
        result += bytes.fromhex('f30f114224')
        result += b'\xF3\x0F\x10\x05'+struct.pack('<i', hit_fraction-query_result-len(result)-8)+b'\xC3'
        payload[query_result:query_result+len(result)] = result
        ap = bytearray()
        for offset in range(0, 80, 16):
            ap += b'\x0F\x10\x05'+struct.pack('<i', ap_locator+offset-get_ap-len(ap)-7)
            ap += b'\x0F\x11\x42'+bytes([offset])
        ap += bytes.fromhex('b001c3')
        payload[get_ap:get_ap+len(ap)] = ap

    kernel = ct.WinDLL('kernel32', use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.c_ulong]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong]
    kernel.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
    allocation = kernel.VirtualAlloc(None, len(payload), 0x3000, 4)
    if not allocation:
        raise OSError('Cannot allocate isolated native movement fixture')
    try:
        ct.memmove(allocation, bytes(payload), len(payload))
        old = ct.c_ulong()
        if not kernel.VirtualProtect(allocation, 0xE000, 0x20, ct.byref(old)):
            raise OSError('Cannot protect isolated executable fixture')
        kernel.FlushInstructionCache(ct.c_void_p(-1), allocation, 0xE000)
        update_rva = 0xC3EBB0 if teleport_policy else 0xC3D350
        update = ct.CFUNCTYPE(None, ct.c_void_p, ct.c_void_p)(allocation+offsets[update_rva])
        world_position = ct.CFUNCTYPE(ct.c_void_p, ct.c_void_p, ct.c_void_p)(allocation+offsets[0x14E240])

        def write(address, data):
            ct.memmove(address, data, len(data))

        def floats(address, values):
            write(address, struct.pack('<4f', *values))

        if teleport_policy:
            write(allocation+query_ctor_pointer, struct.pack('<Q', allocation+query_ctor))
            write(allocation+query_vtable+0x18, struct.pack('<Q', allocation+query_kick))
            floats(allocation+ap_locator+0x20, (0, 0, 0, 1))
            floats(allocation+ap_locator+0x40, (0, 0, 0, 1))
        results = []
        for moving_frame in (False, True):
            cases = ((dt, ground, same_point) for dt in (0.0, 1/60)
                     for ground in (-1.0, 1.0, 0.5) for same_point in (False, True)) if teleport_policy else (
                     (dt, -1.0, False) for dt in (0.0, -0.0, -0.5, 1/60))
            for dt, ground, same_point in cases:
                # Real minimum relevant layouts; unrelated bytes are canaries.
                actor = ct.create_string_buffer(bytes([0xA5])*0x4100)
                component = ct.create_string_buffer(bytes([0xC3])*0x600)
                handle = ct.create_string_buffer(16)
                policy = ct.create_string_buffer(16)
                vtable = ct.create_string_buffer(0x210)
                frame = ct.create_string_buffer(0x60)
                animation = ct.create_string_buffer(0x40)
                actor_at, component_at = ct.addressof(actor), ct.addressof(component)
                write(actor_at, struct.pack('<Q', ct.addressof(vtable)))
                write(ct.addressof(vtable)+0x208, struct.pack('<Q', allocation+publish))
                write(actor_at+0x3BD8, struct.pack('<Q', component_at))
                write(actor_at+0x1A0, struct.pack('<Q', ct.addressof(animation)))
                write(actor_at+0xBC, struct.pack('<I', 37))
                write(ct.addressof(handle)+8, struct.pack('<Q', actor_at))
                write(component_at+0x10, struct.pack('<QI', ct.addressof(handle), 37))
                write(actor_at+0x161A, b'\0')
                write(ct.addressof(policy)+8, b'\1')  # select MoveAtCurrentVelocity in generic policy
                write(actor_at+0x100, bytes(80))
                floats(actor_at+0x120, (0, 0, 0, 1))
                floats(actor_at+0x130, (1, 2, 3, 0))
                floats(actor_at+0x140, (0, 0, 0, 1))
                if moving_frame:
                    floats(ct.addressof(frame), (5, 2, -1, 0))
                    floats(ct.addressof(frame)+16, (0, 0.70710678, 0, 0.70710678))
                    write(ct.addressof(frame)+0x50, struct.pack('<I', 19))
                    write(actor_at+0x10C, struct.pack('<I', 19))
                write(allocation+frame_table, struct.pack('<Q', ct.addressof(frame) if moving_frame else 0))
                floats(component_at+0x1A0, (0, 0.75, 0, 0))
                floats(component_at+0x1B0, (0, 0, 0, 1))
                delta = (0, 0, 0, 0) if same_point else (0.2, 0, -0.3, 0)
                floats(component_at+0x180, delta)
                floats(component_at+0x190, (0, 0, 0, 1))
                out = ct.create_string_buffer(16)
                world_position(actor_at+0x100, out)
                before = struct.unpack('<4f', out.raw)
                floats(component_at+0x300, (before[0], before[1]+0.75, before[2], 0))
                write(allocation+dt_offset, struct.pack('<f', dt))
                write(allocation+publish_count, bytes(4))
                write(allocation+hit_fraction, struct.pack('<ff', ground, 1.0))
                actor_before = actor.raw
                update(policy, actor)
                world_position(actor_at+0x100, out)
                after = struct.unpack('<4f', out.raw)
                velocity = struct.unpack_from('<4f', component, 0x170)
                for axis in range(3):
                    expected = before[axis] + (delta[axis] if teleport_policy or dt > 0 else 0)
                    if teleport_policy and axis == 1 and ground >= 0:
                        # Native probe starts +0.6m, radius0.1m, length1m.
                        # Its correction is explicitly 0.5 - returned hit.
                        expected += 0.5-ground
                    assert abs(after[axis]-expected) < 2e-5, (dt, ground, moving_frame, before, after)
                    assert abs(velocity[axis]-(delta[axis]/dt if dt > 0 else 0)) < 2e-5
                # Native state writes remain inside documented owner fields.
                allowed = set(range(0x100, 0x150)) | {0x72}
                assert all(a == b or index in allowed for index, (a, b)
                           in enumerate(zip(actor_before, actor.raw)))
                assert actor.raw[0x108:0x110] == actor_before[0x108:0x110]
                assert component.raw[0x180:0x1A0] == struct.pack('<8f', *delta, 0, 0, 0, 1)
                assert struct.unpack('<f', ct.string_at(allocation+dt_offset, 4))[0] == struct.unpack('<f', struct.pack('<f', dt))[0]
                results.append({'dt': dt, 'moving_frame': moving_frame,
                                'ground_fraction': ground, 'same_point': same_point,
                                'moved': teleport_policy or dt > 0, 'owner_handle_preserved': True})
        print(json.dumps({'cases': results, 'native_policy_executed': True,
                          'native_policy_rva': hex(update_rva),
                          'native_locator_apply_executed': True,
                          'collision_stubbed_unobstructed': not teleport_policy,
                          'ray_query_results_stubbed': teleport_policy,
                          'animation_ap_maintenance_stubbed': teleport_policy,
                          'request_to_ap_activation_tested': False,
                          'live_relocation_tested': False}))
    finally:
        kernel.VirtualFree(allocation, 0, 0x8000)


class NativeMovementEvidenceTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'win32', 'Windows x64 native fixture')
    def test_actual_teleport_policy_moves_at_zero_time(self):
        completed = subprocess.run([sys.executable, '-B', __file__, '--teleport-child'],
                                   capture_output=True, text=True, timeout=30)
        self.assertEqual(completed.returncode, 0, completed.stdout+completed.stderr)
        report = json.loads(completed.stdout)
        self.assertEqual(report['native_policy_rva'], '0xc3ebb0')
        self.assertEqual(len(report['cases']), 24)
        self.assertTrue(report['ray_query_results_stubbed'])
        self.assertTrue(report['animation_ap_maintenance_stubbed'])
        self.assertFalse(report['collision_stubbed_unobstructed'])
        self.assertFalse(report['request_to_ap_activation_tested'])
        self.assertFalse(report['live_relocation_tested'])

    @unittest.skipUnless(sys.platform == 'win32', 'Windows x64 native fixture')
    def test_original_policy_and_owner_apply(self):
        completed = subprocess.run([sys.executable, '-B', __file__, '--native-child'],
                                   capture_output=True, text=True, timeout=30)
        self.assertEqual(completed.returncode, 0, completed.stdout+completed.stderr)
        report = json.loads(completed.stdout)
        self.assertEqual(len(report['cases']), 8)
        self.assertTrue(report['native_policy_executed'])
        self.assertTrue(report['native_locator_apply_executed'])
        self.assertTrue(report['collision_stubbed_unobstructed'])
        self.assertFalse(report['live_relocation_tested'])


if __name__ == '__main__':
    if '--teleport-child' in sys.argv:
        native_child(teleport_policy=True)
    elif '--native-child' in sys.argv:
        native_child()
    else:
        unittest.main()
