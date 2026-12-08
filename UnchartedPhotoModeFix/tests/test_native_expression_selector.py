"""Execute exact native selector/application on private buffers, never the game.

The cached native config getter, expression apply, frame-count getter and pose
time setter are original executable bytes. The only replaced executed call is
the stack-cookie check. Allocation/resource-error paths are traps: tests use a
valid native-shaped, already-loaded layer. This proves local field/ABI effects,
not renderer appearance or the native allocator's live behavior.
"""
import ctypes as ct
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import unittest

PROJECT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT.parent / "analysis-libs"))
import pefile

GAME = Path(r"Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe")
SHA = "d6aeafb1ad7ec428cc0b4849fd45b0dfb1349e00142b7911d63b407aa4c1a73a"
RANGES = [(0x7DF810,0x7DF817),(0x7DF820,0x7DF829),(0xC14670,0xC1499A),
          (0x1D5000,0x1D5177),(0x18F38B0,0x18F391B),(0x18F3A00,0x18F3A1A)]


def image():
    data=GAME.read_bytes()
    if hashlib.sha256(data).hexdigest()!=SHA:raise ValueError("Unsupported exact executable")
    pe=pefile.PE(data=data,fast_load=True)
    source=(PROJECT/"src/native_expression_selector.hpp").read_text()
    aliases={"getter":0x7DF810,"setter":0x7DF820,"apply":0xC14670}
    guards=re.findall(r"\{(0x[0-9A-Fa-f]+|getter|setter|apply),\{([^}]+)\},(\d+)\}",source)
    if len(guards)!=8:raise ValueError("Selector guard count changed")
    for rva,raw,size in guards:
        address=aliases[rva] if rva in aliases else int(rva,16)
        values=bytes(int(x,16) for x in re.findall(r"0x[0-9A-Fa-f]+",raw))
        if len(values)!=int(size) or pe.get_data(address,int(size))!=values:
            raise ValueError(f"Selector signature differs: {rva}")
    return pe


def child():
    from capstone import Cs,CS_ARCH_X86,CS_MODE_64
    from capstone.x86 import X86_OP_MEM,X86_REG_RIP
    pe=image();size=pe.OPTIONAL_HEADER.SizeOfImage;preferred=pe.OPTIONAL_HEADER.ImageBase
    k=ct.WinDLL("kernel32",use_last_error=True)
    k.VirtualAlloc.argtypes=[ct.c_void_p,ct.c_size_t,ct.c_ulong,ct.c_ulong];k.VirtualAlloc.restype=ct.c_void_p
    k.VirtualProtect.argtypes=[ct.c_void_p,ct.c_size_t,ct.c_ulong,ct.POINTER(ct.c_ulong)]
    k.VirtualFree.argtypes=[ct.c_void_p,ct.c_size_t,ct.c_ulong]
    k.FlushInstructionCache.argtypes=[ct.c_void_p,ct.c_void_p,ct.c_size_t]
    base=k.VirtualAlloc(None,size,0x3000,4)
    if not base:raise ct.WinError(ct.get_last_error())
    def put(address,fmt,*values):ct.memmove(address,struct.pack("<"+fmt,*values),struct.calcsize("<"+fmt))
    def read(address,fmt):return struct.unpack("<"+fmt,ct.string_at(address,struct.calcsize("<"+fmt)))
    buffers=[ct.create_string_buffer(n) for n in (0x500,0x80,0x200,0x20,0x60,0x20,0x100,0x100,0x80,0x60,0x80)]
    config,resource,player,handle,animation,entry,layer,node,asset_handle,asset,vtable=map(ct.addressof,buffers)
    reference=json.loads((PROJECT.parent/"Verification/2026-09-05/Expressions/native-expression-frame-count-111152.json").read_text())
    table=ct.create_string_buffer(b"".join(struct.pack("<Ii",int(e["label_hash"],16),e["frame"]) for e in reference["entries"]))
    try:
        decoder=Cs(CS_ARCH_X86,CS_MODE_64);decoder.detail=True
        for start,end in RANGES:
            raw=pe.get_data(start,end-start);ct.memmove(base+start,raw,len(raw))
            for instruction in decoder.disasm(raw,preferred+start):
                for operand in instruction.operands:
                    if operand.type!=X86_OP_MEM or operand.mem.base!=X86_REG_RIP:continue
                    target=instruction.address+instruction.size+operand.mem.disp-preferred
                    if 0x2800000<=target<0x3000000:
                        length=1024 if target==0x2BEA360 else 64
                        raw=pe.get_data(target,length);ct.memmove(base+target,raw,len(raw))
        # Every unexpected native slow/error/resource creation path fails the
        # private child, rather than masquerading as a successful engine call.
        traps=(0x185180,0x22053E0,0x14DB00,0x172A540,0x1895820,0x1894550)
        for target in traps:ct.memmove(base+target,b"\x0f\x0b",2)
        ct.memmove(base+0x24EAB30,b"\xc3",1)
        code_pages={r&~4095 for start,end in RANGES for r in range(start&~4095,end,4096)}
        code_pages.update(t&~4095 for t in (*traps,0x24EAB30))
        for page in code_pages:
            old=ct.c_ulong()
            if not k.VirtualProtect(base+page,4096,0x20,ct.byref(old)):raise ct.WinError(ct.get_last_error())
        k.FlushInstructionCache(ct.c_void_p(-1),base,size)
        put(base+0x30716E8,"QQII",config,resource,5,1);put(resource+0x58,"I",5)
        put(config+0x46C,"II",0x87EA5D8D,11);put(config+0x478,"Q",ct.addressof(table))
        put(base+0x3EEBE80,"QI",handle,7);put(handle+8,"Q",player);put(player+0xBC,"I",7)
        put(player+0x1A0,"Q",animation);put(animation+0x28,"I",1);put(animation+0x30,"Q",entry)
        put(entry,"I",0x92D9442C);put(entry+8,"Q",layer);put(entry+0x14,"B",1)
        put(layer+0x48,"Q",node);put(layer+0x84,"I",1)
        put(node,"Q",vtable);put(vtable+0x38,"Q",base+0x18F3A00)
        put(node+0x60,"Q",asset_handle);put(asset_handle+0x28,"Q",asset);put(asset+0x22,"H",10)
        getter=ct.CFUNCTYPE(ct.c_int32,ct.c_void_p)(base+0x7DF810)
        setter=ct.CFUNCTYPE(ct.c_int32,ct.c_void_p,ct.c_int32)(base+0x7DF820)
        apply=ct.CFUNCTYPE(None)(base+0xC14670)
        put(base+0x3EC2978,"I",0xDEADBEEF)
        checks=0
        for index in (-2147483648,-1,0,1,10,11,2147483647):
            assert setter(ct.c_void_p(0x1234),index)==index and getter(None)==index
            assert read(base+0x3EC2978,"I")[0]==0xDEADBEEF
            checks+=3
        clock_before=ct.string_at(base+0x37E0250,8)
        for index in range(1,11):
            put(layer+0x28,"4f",.3,.4,.5,.6);put(node+0x7C,"f",.25)
            setter(None,index);apply()
            assert read(layer+0x28,"4f")== (1.,1.,0.,0.)
            assert abs(read(node+0x78,"f")[0]-(index-1))<1e-6
            assert abs(read(node+0x7C,"f")[0]-(index-1)/9)<1e-7
            assert read(node+0x80,"f")[0]==.25
            assert read(player+0x72,"B")[0]==1
            checks+=5
        # None executes the exact native path, without invoking the pose setter,
        # changing the node, or touching unrelated layer/control/clock storage.
        node_before=ct.string_at(node,0x100);entry_before=ct.string_at(entry,0x20)
        animation_before=ct.string_at(animation,0x60);layer_before=ct.string_at(layer,0x100)
        setter(None,0);apply();after=ct.string_at(layer,0x100)
        expected=bytearray(layer_before);expected[0x28:0x38]=bytes(16);expected[0x3D]=1
        assert after==expected and ct.string_at(node,0x100)==node_before
        assert ct.string_at(entry,0x20)==entry_before and ct.string_at(animation,0x60)==animation_before
        assert ct.string_at(base+0x37E0250,8)==clock_before
        checks+=5
        # Repeating None and absence of an enabled layer are native no-ops.
        apply();assert ct.string_at(layer,0x100)==after
        put(entry+0x14,"B",0);apply();assert ct.string_at(layer,0x100)==after
        put(player+0xBC,"I",8);setter(None,10);apply();assert ct.string_at(layer,0x100)==after
        checks+=3
        print(json.dumps(dict(checks=checks,game_process_access=False,original_config_fast_path=True,
                              original_all_ten=True,original_none_exact=True)))
    finally:k.VirtualFree(base,0,0x8000)


class NativeSelectorTests(unittest.TestCase):
    def test_source_signatures(self):image()
    @unittest.skipUnless(sys.platform=="win32","Windows x64 native fixture")
    def test_original_native_application(self):
        result=subprocess.run([sys.executable,"-B",__file__,"--child"],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        report=json.loads(result.stdout)
        self.assertEqual(report["checks"],79)
        self.assertTrue(report["original_none_exact"])


if __name__=="__main__":
    if "--child" in sys.argv:child()
    else:unittest.main()
