"""Remove only embedded game root signatures for the isolated fixture layout.

Pins both captured containers; verifies DXIL instructions stay byte-identical.
Original capture files are read-only. The runtime matches the original hashes.
"""
import argparse
import ctypes as ct
import hashlib
from pathlib import Path
import struct
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from build_shadow_blend import GUID, HRESULT, guid, check, method, release, blob_bytes

HASHES = ('9344b7b534a168e2c165f66b044a1c35cf42656bee6c80abb16f969afbdff796',
          '7c0ce0f98712aa61c4ae3c3b6015d76f4da14b72c04ff85ecfaa331864ffbfc0')


def parts(data):
    offsets = struct.unpack_from('<' + str(struct.unpack_from('<I', data, 28)[0]) + 'I', data, 32)
    return {data[o:o+4]: data[o+8:o+8+struct.unpack_from('<I', data, o+4)[0]] for o in offsets}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--dxc', type=Path, required=True)
    p.add_argument('--capture', type=Path, required=True)
    a = p.parse_args()
    output = Path(__file__).resolve().parents[1] / 'build/shadow_blend/native'
    output.mkdir(parents=True, exist_ok=True)
    library = ct.WinDLL(str(a.dxc))
    create = library.DxcCreateInstance
    create.argtypes = [ct.POINTER(GUID), ct.POINTER(GUID), ct.POINTER(ct.c_void_p)]
    create.restype = HRESULT
    utils = ct.c_void_p()
    check(create(ct.byref(guid('6245d6af-66e0-48fd-80b4-4d271796748c')),
                 ct.byref(guid('4605c4cb-2019-492a-ada4-65f20bb7d67f')), ct.byref(utils)))
    try:
        for digest in HASHES:
            raw = (a.capture / (digest + '.dxbc')).read_bytes()
            if hashlib.sha256(raw).hexdigest() != digest:
                raise ValueError('Captured native shader hash mismatch')
            memory = ct.create_string_buffer(raw)
            source, builder, operation, result = (ct.c_void_p() for _ in range(4))
            try:
                check(method(utils, 4, HRESULT, ct.c_void_p, ct.c_uint32, ct.c_uint32, ct.POINTER(ct.c_void_p))(
                    utils, memory, len(raw), 0, ct.byref(source)))
                check(create(ct.byref(guid('94134294-411f-4574-b4d0-8741e25240d2')),
                             ct.byref(guid('334b1f50-2292-4b35-99a1-25588d8c17fe')), ct.byref(builder)))
                check(method(builder, 3, HRESULT, ct.c_void_p)(builder, source))
                check(method(builder, 5, HRESULT, ct.c_uint32)(builder, int.from_bytes(b'RTS0', 'little')))
                check(method(builder, 6, HRESULT, ct.POINTER(ct.c_void_p))(builder, ct.byref(operation)))
                status = HRESULT()
                check(method(operation, 3, HRESULT, ct.POINTER(HRESULT))(operation, ct.byref(status)))
                check(status.value)
                check(method(operation, 4, HRESULT, ct.POINTER(ct.c_void_p))(operation, ct.byref(result)))
                stripped = blob_bytes(result)
                before, after = parts(raw), parts(stripped)
                assert b'RTS0' not in after
                assert all(after[key] == value for key, value in before.items() if key != b'RTS0')
                (output / (digest + '.dxbc')).write_bytes(stripped)
            finally:
                for pointer in (result, operation, builder, source):
                    release(pointer)
    finally:
        release(utils)
    print('Prepared two pinned native shader fixtures; all non-root-signature parts unchanged.')


if __name__ == '__main__':
    main()
