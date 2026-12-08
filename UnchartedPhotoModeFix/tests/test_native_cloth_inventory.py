"""Run original native FgData allocation/traversal in a private child process.

Only the record constructor, memset and stack-cookie check are fixture
boundaries. The allocator's real bit operations, slot choice, retirement and
native traversal execute unchanged. No game process is opened or modified.
"""
import ctypes as ct
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import unittest

ROOT=Path(__file__).resolve().parents[2]

def child():
    sys.path.insert(0,str(ROOT/'analysis-libs'))
    sys.path.insert(0,str(ROOT/'PlaybackResearch'))
    from research_cinematic_rewind import checked_image
    pe=checked_image();kernel=ct.WinDLL('kernel32',use_last_error=True)
    kernel.VirtualAlloc.argtypes=[ct.c_void_p,ct.c_size_t,ct.c_ulong,ct.c_ulong];kernel.VirtualAlloc.restype=ct.c_void_p
    kernel.VirtualProtect.argtypes=[ct.c_void_p,ct.c_size_t,ct.c_ulong,ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes=[ct.c_void_p,ct.c_size_t,ct.c_ulong]
    image=kernel.VirtualAlloc(None,pe.OPTIONAL_HEADER.SizeOfImage,0x3000,4)
    if not image:raise OSError('Cannot allocate native fixture')
    objects=[];callbacks=[];checks=0
    def buffer(n):
        b=ct.create_string_buffer(n);objects.append(b);return ct.addressof(b)
    def put(at,fmt,*v):ct.memmove(at,struct.pack(fmt,*v),struct.calcsize(fmt))
    def get(at,fmt):return struct.unpack(fmt,ct.string_at(at,struct.calcsize(fmt)))
    def check(value,why):
        nonlocal checks
        checks+=1
        if not value:raise AssertionError(why)
    def redirect(rva,proto,fn):
        callback=proto(fn);callbacks.append(callback)
        code=b'\x48\xb8'+struct.pack('<Q',ct.cast(callback,ct.c_void_p).value)+b'\xff\xe0'
        ct.memmove(image+rva,code,len(code))
    ranges=[(0x177F7F0,0x177FA63),(0x177FA70,0x177FC04),(0x1783380,0x17834F6),
            (0x1783C60,0x1783CC5),(0x1783D60,0x1783DF0),(0x1780CCE,0x1780CFC)]
    try:
        for section in pe.sections:
            raw=section.get_data();ct.memmove(image+section.VirtualAddress,raw,len(raw))
        ct.memmove(image+0x24EAB30,b'\xc3',1)
        redirect(0x24ECF80,ct.CFUNCTYPE(ct.c_void_p,ct.c_void_p,ct.c_int,ct.c_size_t),
                 lambda p,v,n:(ct.memset(p,v,n),p)[1])
        redirect(0x18C4AD0,ct.CFUNCTYPE(ct.c_void_p,ct.c_void_p),lambda p:(ct.memset(p,0,0x380),p)[1])
        pool=buffer(1536*0x380);actor=buffer(0xC0);indirect=buffer(16)
        put(actor+0xA8,'<Q',indirect);put(actor+0xBC,'<I',71);put(indirect+8,'<Q',actor)
        ct.memset(image+0x66CE200,0,0x2000);put(image+0x66D0200,'<Q',pool)
        old=ct.c_ulong()
        for section in pe.sections:
            if section.Characteristics&0x20000000:
                if not kernel.VirtualProtect(image+section.VirtualAddress,max(section.Misc_VirtualSize,section.SizeOfRawData),0x20,ct.byref(old)):
                    raise OSError('Cannot protect original native text')
        allocate=ct.CFUNCTYPE(ct.c_void_p,ct.c_void_p,ct.c_uint32,ct.c_void_p)(image+0x177F7F0)
        retire=ct.CFUNCTYPE(None,ct.c_void_p,ct.c_void_p)(image+0x177FA70)
        merge=ct.CFUNCTYPE(None,ct.c_void_p,ct.c_void_p,ct.c_void_p)(image+0x1783C60)
        traverse=ct.CFUNCTYPE(None,ct.c_void_p,ct.c_void_p,ct.c_void_p,ct.c_void_p)(image+0x1783380)
        first=allocate(None,0,actor)
        check(first==pool,'first original allocation uses slot0')
        check(get(first+0x1A8,'<QI')==(indirect,71),'original allocator writes exact owner generation handle')
        check(get(image+0x66CE200,'<Q')[0]==1,'original allocation marks pending allocation bit')
        merge(image+0x66CE400,image+0x66CE400,image+0x66CE200)
        check(get(image+0x66CE400,'<Q')[0]==1,'original frame-start OR carries pending into initialized set')
        ct.memset(image+0x66CE200,0,512)
        second=allocate(None,0,actor)
        check(second==pool+0x380,'allocator skips initialized slot and proves380stride')
        retire(None,first)
        check(not(get(image+0x66CE400,'<Q')[0]&1),'retirement clears initialized bit')
        check(get(image+0x66CE600,'<Q')[0]&1,'retirement preserves reserved bit until reclamation')
        check(allocate(None,0,actor)==pool+2*0x380,'allocator cannot reuse deferred-free record')
        ct.memset(image+0x66CE200,0,0x600)
        ct.memset(image+0x66CE200,255,1536//8)
        check(not allocate(None,0,actor),'real allocator rejects capacity1536')
        mask=buffer(512);visited=[]
        @ct.CFUNCTYPE(None,ct.c_void_p,ct.c_void_p)
        def visit(data,argument):visited.append((data,argument))
        callbacks.append(visit)
        for i in [0,63,64,741,1535,1536]:
            at=mask+(i//64)*8;put(at,'<Q',get(at,'<Q')[0]|(1<<(i%64)))
        ct.memset(image+0x66CE600,0,512)
        traverse(None,mask,ct.cast(visit,ct.c_void_p),0x1234)
        check(visited==[(pool+i*0x380,0x1234) for i in [0,63,64,741,1535]],'original traversal bounds1536andexactcallbackABI')
        visited.clear();put(image+0x66CE600+(741//64)*8,'<Q',1<<(741%64))
        traverse(None,mask,ct.cast(visit,ct.c_void_p),0x1234)
        check(visited==[(pool+i*0x380,0x1234) for i in [0,63,64,1535]],'native traversal skips deferred-free bit')
        result=dict(checks=checks,game_sha256=hashlib.sha256(pe.__data__).hexdigest(),
                    native_ranges=[dict(start=hex(a),end=hex(b),sha256=hashlib.sha256(pe.get_data(a,b-a)).hexdigest()) for a,b in ranges],
                    boundaries=['FgData constructor: zero private380-byte record','memset','stack-cookie check'],
                    limitation='Exact isolated native allocator/traversal proof; no game input or runtime installation.')
        path=ROOT/'Verification'/'native-cloth-inventory-20260905'/'original-native-fixture.json'
        path.parent.mkdir(parents=True,exist_ok=True);path.write_text(json.dumps(result,indent=2)+'\n')
        print(json.dumps(result))
    finally:kernel.VirtualFree(image,0,0x8000)

class NativeInventoryTest(unittest.TestCase):
    def test_original_allocator_and_traversal(self):
        result=subprocess.run([sys.executable,'-B',__file__,'--child'],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertEqual(json.loads(result.stdout)['checks'],11)

if __name__=='__main__':child() if '--child' in sys.argv else unittest.main()
