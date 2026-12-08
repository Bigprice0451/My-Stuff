"""Read a bounded snapshot of Chloe's owned gear; never write memory or send input.

Run on Windows x64 with the supported game's PID and main-module base address.
Use while the game is paused for a coherent snapshot. Entity addresses are
diagnostic observations only and must never be reused to change the process.
"""
import argparse
import ctypes as ct
from ctypes import wintypes as wt
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import struct

GAME = Path(r'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe')
GAME_SHA256 = 'd6aeafb1ad7ec428cc0b4849fd45b0dfb1349e00142b7911d63b407aa4c1a73a'
TAGS = {0x555efb8d: 'gun_holster', 0xaee463ad: 'ropeAttach',
        0x9706055e: 'flashlightAttach', 0x61a48e01: 'rightHand', 0xe446a2ce: 'leftHand',
        0x00ad047a: 'targSpineProp', 0x754d9c3b: 'observed_stowed_c4',
        0x7fe3861a: 'observed_holstered_piton'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pid', type=int)
    parser.add_argument('base', type=lambda v: int(v, 0))
    parser.add_argument('--output', type=Path)
    parser.add_argument('--include-geometry', action='store_true', help='Include bounded body render-resource metadata')
    args = parser.parse_args()
    kernel = ct.WinDLL('kernel32', use_last_error=True)
    kernel.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
    kernel.OpenProcess.restype = wt.HANDLE
    kernel.CloseHandle.argtypes = [wt.HANDLE]
    kernel.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ct.POINTER(wt.DWORD)]
    kernel.ReadProcessMemory.argtypes = [wt.HANDLE, ct.c_void_p, ct.c_void_p, ct.c_size_t, ct.POINTER(ct.c_size_t)]
    handle = kernel.OpenProcess(0x1010, False, args.pid)  # Limited query + read, no write rights.
    if not handle:
        raise ct.WinError(ct.get_last_error())

    def read(address, fmt):
        size = struct.calcsize('<' + fmt)
        buffer, count = ct.create_string_buffer(size), ct.c_size_t()
        if not kernel.ReadProcessMemory(handle, address, buffer, size, ct.byref(count)) or count.value != size:
            raise OSError(f'Cannot read {address:#x}; refresh the process/scene')
        values = struct.unpack('<' + fmt, buffer.raw)
        return values[0] if len(values) == 1 else values

    def resolve(address):
        indirect, generation = read(address, 'QI')
        if not indirect or not generation:
            return None
        entity = read(indirect + 8, 'Q')
        return entity if entity and read(entity + 0xbc, 'I') == generation else None

    def describe(entity):
        return dict(address=hex(entity), vtable_rva=hex(read(entity, 'Q')-args.base),
                    name=read(entity+8, '32s').split(b'\0')[0].decode('ascii', 'replace'),
                    generation=read(entity+0xbc, 'I'), art=hex(read(entity+0x170, 'I')))

    def visibility(entity):
        controller = read(entity+0x198, 'Q')
        count, entries = read(controller+0x14, 'I'), read(controller+8, 'Q')
        if not entries or not 0 < count <= 64:
            raise ValueError('Unexpected visual entry table')
        result = []
        for index in range(count):
            entry = entries + index*0x250
            lod_count = read(entry+0x242, 'B')
            if not 0 < lod_count <= 12:
                raise ValueError('Unexpected LOD count')
            lod_masks = []
            for lod in range(lod_count):
                record = entry + lod*0x20
                draw, allocated = read(record, 'Q'), read(record+0x10, 'Q')
                if allocated:
                    if not draw:
                        raise ValueError('Allocated LOD without a draw record')
                    lod_masks.append(read(draw+0x1a0, 'B'))
            result.append(dict(native_masks=read(entry+0x243, '4B'), lod_masks=lod_masks))
        return dict(controller=hex(controller), own=read(controller+0x1c, 'B'),
                    inherited=read(controller+0x1d, 'B'), entries=result)

    try:
        path, length = ct.create_unicode_buffer(32768), wt.DWORD(32768)
        if not kernel.QueryFullProcessImageNameW(handle, 0, path, ct.byref(length)) or Path(path.value) != GAME:
            raise ValueError('Unexpected process path')
        with GAME.open('rb') as file:
            if hashlib.file_digest(file, 'sha256').hexdigest() != GAME_SHA256:
                raise ValueError('Unsupported executable')
        if read(args.base, '2s') != b'MZ' or read(args.base+0xc15f58, '7s') != bytes.fromhex('0f94052ec62a03'):
            raise ValueError('Unexpected module base or Photo Mode signature')
        player = resolve(args.base+0x3eebe80)
        if not player or read(player, 'Q') != args.base+0x2a4bfe8:
            raise ValueError('No current Player')

        def attachment(entity):
            owner = resolve(entity+0x4e0)
            if owner != player:
                return dict(parent=hex(owner or 0))
            table = read(player+0x1e0, 'Q')
            count, entries = read(table+4, 'I'), read(table+8, 'Q')
            index = read(entity+0x688, 'B')
            if not entries or not 0 < count <= 256 or index >= count:
                raise ValueError('Unexpected attachment table')
            tag = read(entries+index*0x30+0x20, 'I')
            return dict(parent=hex(owner), index=index, tag=hex(tag), name=TAGS.get(tag, 'unknown'))

        def item(entity, attached=True):
            result = dict(**describe(entity), visibility=visibility(entity))
            if attached:
                result['attachment'] = attachment(entity)
            return result

        controller = read(player+0x1d88, 'Q')
        if read(controller, 'Q') != args.base+0x2a47f90 or read(controller+0x108, 'Q') != player:
            raise ValueError('Unexpected weapon controller owner')
        result = dict(utc=datetime.now(timezone.utc).isoformat(), pid=args.pid, base=hex(args.base),
                      photo_mode=read(args.base+0x3ec258c, 'B'), player=describe(player), weapons=[])
        if args.include_geometry:
            visual = read(player+0x198, 'Q')
            entries, count = read(visual+8, 'Q'), read(visual+0x14, 'I')
            if not entries or not 0 < count <= 32:
                raise ValueError('Unexpected body visual groups')
            groups = []
            for group_index in range(count):
                entry = entries+group_index*0x250
                levels = read(entry+0x242, 'B')
                if not 0 < levels <= 12:
                    raise ValueError('Unexpected body LOD count')
                group = dict(entry=hex(entry), slots=[])
                for level in range(levels):
                    draw, descriptor = read(entry+level*0x20, 'Q'), read(entry+level*0x20+0x10, 'Q')
                    if not draw or not descriptor:
                        continue
                    name_pointer = read(descriptor, 'Q')
                    group['slots'].append(dict(level=level, draw=hex(draw), descriptor=hex(descriptor),
                        name=read(name_pointer, '192s').split(b'\0')[0].decode('ascii', 'replace'),
                        descriptor_bytes=read(descriptor, '256s').hex(), draw_bytes=read(draw, '640s').hex()))
                groups.append(group)
            result['body_geometry'] = dict(visual=hex(visual), groups=groups)
        for slot in range(23):
            entity = resolve(controller+0x148+slot*0x10)
            if entity:
                result['weapons'].append(dict(slot=slot, **item(entity)))
        grapple = read(player+0x1e58, 'Q')
        if read(grapple, 'Q') != args.base+0x2a216c8 or read(grapple+0x108, 'Q') != player:
            raise ValueError('Unexpected grapple controller owner')
        coil = resolve(grapple+0x570)
        result['coil'] = dict(**item(coil, False), parent=hex(resolve(coil+0x1280) or 0)) if coil else None
        flashlight = resolve(args.base+0x3ecea68)
        result['flashlight'] = item(flashlight) if flashlight else None
        prop_table = read(player+0x1b10, 'Q')
        if read(prop_table, 'Q') != args.base+0x2904088:
            raise ValueError('Unexpected player prop table')
        prop_count, prop_entries = read(prop_table+0x58, 'I'), read(prop_table+0x60, 'Q')
        if not 0 <= prop_count <= 64 or (prop_count and not prop_entries):
            raise ValueError('Unexpected player prop bounds')
        result['pitons'] = []
        for index in range(prop_count):
            entry = prop_entries+index*0x28
            entity = resolve(entry+8)
            if not entity or read(entity, 'Q') != args.base+0x290db20:
                continue
            alias = read(entry+0x20, 'Q')
            name_pointer = read(alias+0x20, 'Q') if alias else 0
            name = read(name_pointer, '64s').split(b'\0')[0].decode('ascii', 'replace') if name_pointer else None
            result['pitons'].append(dict(slot=index, alias=name, **item(entity)))
        encoded = json.dumps(result, indent=2)+'\n'
        if args.output:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            with args.output.open('x', encoding='utf-8') as file:
                file.write(encoded)
        print(encoded)
    finally:
        kernel.CloseHandle(handle)


if __name__ == '__main__':
    main()
