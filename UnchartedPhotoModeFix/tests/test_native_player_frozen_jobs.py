"""Execute original native job construction/paused gating in a private process.

The native scheduler is NOT called and no game process is opened. Native job
descriptors are constructed into private buffers; their BeginStep, process
callback, TLS and dependency services are explicit recorder stubs. This proves
the per-character job-data ownership, branch and zero-dt ABI, not a complete
animation graph transition or a safe live relocation.
"""
import ctypes as ct
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import unittest

from test_native_player_placement import executable


def native_child():
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    from capstone.x86 import X86_OP_MEM, X86_OP_IMM, X86_REG_RIP
    pe = executable()
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    decoder.detail = True
    image_base = pe.OPTIONAL_HEADER.ImageBase
    functions = {0x1781390: (0x1781694, 0), 0x1A911A0: (0x1A91427, 0x1000),
                 0x1E45980: (0x1E45C0A, 0x2000),
                 0x18A5F10: (0x18A5F83, 0x2400), 0x18A5F90: (0x18A6003, 0x2500)}
    payload = bytearray(0x10000)
    event, release, begin, post, tls, cookie, trap = range(0x3000, 0x3700, 0x100)
    record = 0xF000
    stubs = {0x15B4090: event, 0x15A850: release, 0x1A78A60: begin,
             0x1A8F9D0: post, 0x16A2ED0: tls, 0x24EAB30: cookie,
             0x18A9F00: trap}
    constants = {}
    next_constant = 0x5000
    for rva, (end, at) in functions.items():
        code = bytearray(pe.get_data(rva, end-rva))
        for ins in decoder.disasm(code, image_base+rva):
            relative = ins.address-image_base-rva
            next_instruction = at+relative+ins.size
            for operand in ins.operands:
                if operand.type == X86_OP_MEM and operand.mem.base == X86_REG_RIP:
                    target = ins.address+ins.size+operand.mem.disp-image_base
                    # Job function addresses are data here, never dispatched.
                    if target in functions:
                        destination = functions[target][1]
                    elif target in (0x1A928F0, 0x1A92A00):
                        destination = trap
                    else:
                        if target not in constants:
                            size = 1024 if target == 0x2BEA360 else 128
                            constants[target] = next_constant
                            payload[next_constant:next_constant+size] = pe.get_data(target, size)
                            next_constant += size
                        destination = constants[target]
                    struct.pack_into('<i', code, relative+ins.disp_offset, destination-next_instruction)
            if ins.mnemonic in ('call', 'jmp') and ins.operands[0].type == X86_OP_IMM:
                target = ins.operands[0].imm-image_base
                if rva <= target < end:
                    continue
                destination = stubs.get(target)
                if destination is None or ins.size != 5:
                    raise ValueError(f'Unreviewed native external branch {ins.address:X} -> {target:X}')
                struct.pack_into('<i', code, relative+1, destination-next_instruction)
        payload[at:at+len(code)] = code
    if next_constant >= 0xE000:
        raise ValueError('Fixture constant region overflow')

    # Stub register preservation is stricter than the ABI: several native leaf
    # calls rely on compiler-known preservation of nominally volatile registers.
    payload[event:event+6] = bytes.fromhex('b834120000c3')
    release_code = b'\xFF\x05'+struct.pack('<i', record+4-release-6)
    begin_code = (b'\xFF\x05'+struct.pack('<i', record-begin-6)
                  +b'\xF3\x0F\x11\x0D'+struct.pack('<i', record+8-begin-14))
    # Recorder stores the two post-stage flags as a bitmask and counts calls.
    post_code = (b'\x09\x0D'+struct.pack('<i', record+12-post-6)
                 +b'\xFF\x05'+struct.pack('<i', record+16-post-12))

    def recorder(at, prefix, marker=None):
        code = bytearray(prefix+b'\x50')  # preserve RAX
        code += b'\x8B\x05'+struct.pack('<i', record+32-at-len(code)-6)
        code += b'\xC1\xE0\x08'
        code += b'\x09\xC8' if marker is None else b'\x0D'+struct.pack('<I', marker)
        code += b'\x89\x05'+struct.pack('<i', record+32-at-len(code)-6)
        code += b'\x58\xC3'
        payload[at:at+len(code)] = code

    recorder(release, release_code, 0xFF)
    recorder(begin, begin_code, 1)
    recorder(post, post_code)
    payload[tls:tls+8] = b'\x48\x89\x0D'+struct.pack('<i', record+24-tls-7)+b'\xC3'
    payload[cookie] = 0xC3
    payload[trap:trap+2] = b'\x0F\x0B'
    kernel = ct.WinDLL('kernel32', use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.c_ulong]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong, ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_ulong]
    kernel.FlushInstructionCache.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_size_t]
    allocation = kernel.VirtualAlloc(None, len(payload), 0x3000, 4)
    if not allocation:
        raise OSError('Cannot allocate private native job fixture')
    try:
        ct.memmove(allocation, bytes(payload), len(payload))
        old = ct.c_ulong()
        if not kernel.VirtualProtect(allocation, 0xF000, 0x20, ct.byref(old)):
            raise OSError('Cannot protect private native code')
        kernel.FlushInstructionCache(ct.c_void_p(-1), allocation, 0xF000)
        create = ct.CFUNCTYPE(None, ct.c_void_p, ct.c_void_p)(allocation)
        step = ct.CFUNCTYPE(None, ct.c_void_p)(allocation+0x1000)
        initialize_params = ct.CFUNCTYPE(ct.c_void_p, ct.c_void_p)(allocation+0x2000)
        fade_functions = [ct.CFUNCTYPE(None, ct.c_void_p, ct.c_float)(allocation+offset)
                          for offset in (0x2400, 0x2500)]

        def write(address, fmt, *values):
            data = struct.pack('<'+fmt, *values)
            ct.memmove(address, data, len(data))

        def aligned(size, alignment=128):
            owner = ct.create_string_buffer(size+alignment)
            return owner, (ct.addressof(owner)+alignment-1)&-alignment

        crc = struct.unpack('<256I', pe.get_data(0x2BEA360, 1024))
        player_hash = 0
        for char in b'Player':
            player_hash = ((player_hash << 8)^crc[(player_hash>>24)^char])&0xFFFFFFFF
        cases = []
        for player_type in (False, True):
            for paused in (True, False):
                data, actor, indirect, control = [ct.create_string_buffer(size)
                                                 for size in (0x300, 0x200, 16, 0x300)]
                context, jobs = ct.create_string_buffer(0x80), ct.create_string_buffer(0x70)
                arrays = [aligned(0x100) for _ in range(6)]
                data_at, actor_at, control_at, jobs_at = map(ct.addressof, (data, actor, control, jobs))
                write(actor_at+0x38, 'I', player_hash if player_type else 0)
                write(actor_at+0xBC, 'I', 37)
                write(ct.addressof(indirect)+8, 'Q', actor_at)
                write(data_at+0x1A8, 'QI', ct.addressof(indirect), 37)
                write(data_at+0x10, 'Q', control_at)
                write(data_at, 'I', 0x48)  # exact two post-stage flags
                write(data_at+0xC, 'f', 1.0)
                write(data_at+0x2D4, 'f', 0.0)
                write(jobs_at+0x10, 'fB', 0.0, int(paused))
                write(ct.addressof(context)+0x68, 'Q', jobs_at)
                for index, (_, address) in enumerate(arrays):
                    write(ct.addressof(context)+(index//3)*0x30+(index%3)*8, 'Q', address)
                create(data, context)
                assert struct.unpack_from('<Q', context, 0x68)[0] == jobs_at+0x38
                assert struct.unpack_from('<QQ', jobs) == (control_at, data_at)
                assert jobs.raw[0x14] == paused  # creator preserves scheduler ownership
                group = 0 if player_type else 3
                descriptors = [ct.string_at(arrays[index][1], 0x80) for index in range(group, group+3)]
                assert [struct.unpack_from('<Q', item, 8)[0] for item in descriptors] == [jobs_at]*3
                assert struct.unpack_from('<Q', descriptors[0])[0] == allocation+0x1000
                assert struct.unpack_from('<Q', jobs, 0x30)[0] == 0x1234
                ct.memset(allocation+record, 0, 64)
                original_job = jobs.raw
                step(jobs)
                begins, releases, dt, flags, posts = struct.unpack('<IIfII', ct.string_at(allocation+record, 20))
                assert begins == (0 if paused else 1)
                assert releases == 1
                assert dt == 0.0
                assert (flags, posts) == ((0, 0) if paused else (0x48, 2))
                sequence = struct.unpack('<I', ct.string_at(allocation+record+32, 4))[0]
                assert sequence == (0xFF if paused else 0x010840FF)
                assert struct.unpack('<Q', ct.string_at(allocation+record+24, 8))[0] == 0
                assert jobs.raw == original_job
                assert control.raw[0x2AA] == (0 if paused else 1)
                cases.append(dict(player_type=player_type, paused=paused,
                                  shared_job_data=True, begin_calls=begins, effective_dt=dt,
                                  post_flags=flags, dependency_releases=releases))
        params = ct.create_string_buffer(0x110)
        initialize_params(params)
        blend_in, blend_out = struct.unpack_from('<ff', params, 0x14)
        assert blend_in == 0 and blend_out == struct.unpack('<f', bytes.fromhex('ffff7f7f'))[0]
        # FC82EF..FC8313 substitutes blend-in when blend-out is FLT_MAX.
        instance = ct.create_string_buffer(0x1C0)
        write(ct.addressof(instance)+0x150, 'ff', blend_in, blend_in)
        write(ct.addressof(instance)+0x15C, 'ff', blend_in, blend_in)
        for function in fade_functions:
            function(instance, 0.0)
        assert struct.unpack_from('<f', instance, 0x158)[0] == 1.0
        assert struct.unpack_from('<f', instance, 0x164)[0] == 1.0
        print(json.dumps(dict(cases=cases, native_creator_executed=True,
                              native_first_job_executed=True, native_zero_blend_weights=[1, 1],
                              begin_step_and_post_callbacks_stubbed=True,
                              native_scheduler_called=False, game_process_opened=False)))
    finally:
        kernel.VirtualFree(allocation, 0, 0x8000)


class NativeFrozenJobTests(unittest.TestCase):
    def test_complete_hook_prefixes_match_supported_executable(self):
        pe = executable()
        header = (Path(__file__).parent / 'native_character_refresh_prefixes.hpp').read_text()
        addresses = dict(creator=0x1781390, first=0x1A911A0, second=0x1A928F0,
                         third=0x1A92A00, begin=0x1A78A60,
                         scheduler=0x17816B0, publisher=0x15B4560)
        for name, rva in addresses.items():
            match = re.search(r'native_'+name+r'_prefix\{([^}]+)\}', header)
            self.assertIsNotNone(match, name)
            prefix = bytes(int(value.strip(), 16) for value in match[1].split(','))
            self.assertEqual(pe.get_data(rva, len(prefix)), prefix, name)
        self.assertEqual(pe.get_data(0x17822D1, 10), bytes.fromhex('B2 01 48 8B CE E8 85 22 E3 FF'))

    @unittest.skipUnless(sys.platform == 'win32', 'Windows x64 native fixture')
    def test_original_per_character_job_and_zero_time_branch(self):
        result = subprocess.run([sys.executable, '-B', __file__, '--native-child'],
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(len(report['cases']), 4)
        self.assertEqual(report['native_zero_blend_weights'], [1, 1])
        self.assertFalse(report['native_scheduler_called'])
        self.assertFalse(report['game_process_opened'])


if __name__ == '__main__':
    native_child() if '--native-child' in sys.argv else unittest.main()
