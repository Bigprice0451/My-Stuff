"""Check source guards and execute isolated original native sun math/setters.

This never opens or changes the game process. Original code is copied into a
private child allocation; CRT math is resolved locally. FMENU notification and
config lookup are explicit fixture stubs, with a synthetic config. This proves
the native math/field ABI, not lighting, shadows, or live exit restoration.
Run: python -B tests/test_native_sun.py
"""
import argparse
import ctypes as ct
import hashlib
import json
import math
from pathlib import Path
import random
import re
import struct
import subprocess
import sys
import unittest

PROJECT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT.parent / "analysis-libs"))
sys.path.insert(0, str(PROJECT.parent / "PoseLibrary"))
from read_photo_runtime import GAME, GAME_SHA256, sha, ReadProcess
import pefile


def verified_image():
    if sha(GAME) != GAME_SHA256:
        raise ValueError("Unsupported exact game executable")
    pe = pefile.PE(str(GAME), fast_load=True)
    source = (PROJECT / "src/native_sun_runtime.hpp").read_text(encoding="utf-8")
    guards = re.findall(r"\{(0x[0-9A-Fa-f]+),\{([^}]+)\},(\d+)\}", source)
    if len(guards) != 11:
        raise ValueError("Unexpected source guard format/count")
    for rva, raw, size in guards:
        values = bytes(int(x,16) for x in re.findall(r"0x[0-9A-Fa-f]+",raw))
        if len(values) != int(size) or pe.get_data(int(rva,16),int(size)) != values:
            raise ValueError(f"Native sun guard changed at {rva}")
    return pe


def child():
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP
    pe = verified_image()
    size = pe.OPTIONAL_HEADER.SizeOfImage
    preferred = pe.OPTIONAL_HEADER.ImageBase
    kernel = ct.WinDLL("kernel32", use_last_error=True)
    kernel.VirtualAlloc.argtypes = [ct.c_void_p,ct.c_size_t,ct.c_ulong,ct.c_ulong]
    kernel.VirtualAlloc.restype = ct.c_void_p
    kernel.VirtualProtect.argtypes = [ct.c_void_p,ct.c_size_t,ct.c_ulong,ct.POINTER(ct.c_ulong)]
    kernel.VirtualFree.argtypes = [ct.c_void_p,ct.c_size_t,ct.c_ulong]
    kernel.FlushInstructionCache.argtypes = [ct.c_void_p,ct.c_void_p,ct.c_size_t]
    base = kernel.VirtualAlloc(None,size,0x3000,4)
    if not base: raise ct.WinError(ct.get_last_error())
    config = ct.create_string_buffer(0x700)
    struct.pack_into("<2f",config,0x604,-90,90)
    ranges = [(0xC1D160,0xC1D218),(0xC1D220,0xC1D31C),(0xC1D320,0xC1D3A0),
              (0xC1D4F0,0xC1D616),(0xC1D760,0xC1D85A)]
    imports = {0x24ED256:"atan2f",0x24ED25C:"cosf",0x24ED262:"sinf",
               0x24ED2B6:"asinf",0x255E2D4:"fmodf"}
    stubs = {0x1D5000:b"\x48\xb8"+struct.pack("<Q",ct.addressof(config))+b"\xc3",
             0xC21E30:b"\xc3",0x24EAB30:b"\xc3"}
    pe.parse_data_directories(directories=[1])
    crt = ct.WinDLL("ucrtbase")
    for index,(rva,name) in enumerate(imports.items()):
        thunk = pe.get_data(rva,6)
        if thunk[:2] != b"\xff\x25": raise ValueError("Unexpected original math thunk")
        iat = preferred+rva+6+struct.unpack_from("<i",thunk,2)[0]
        matches = [entry.name.decode() for lib in pe.DIRECTORY_ENTRY_IMPORT
                   for entry in lib.imports if entry.address==iat and entry.name]
        if matches != [name]: raise ValueError("Original math import mismatch")
        address = ct.cast(getattr(crt,name),ct.c_void_p).value
        # Original import thunks are only six bytes apart. Preserve that size
        # and keep fixture-owned pointer slots separate from executable code.
        slot=0x7000000+index*16
        ct.memmove(base+slot,struct.pack("<Q",address),8)
        stubs[rva]=b"\xff\x25"+struct.pack("<i",slot-rva-6)
    decoder=Cs(CS_ARCH_X86,CS_MODE_64);decoder.detail=True
    try:
        for start,end in ranges:
            raw=pe.get_data(start,end-start)
            ct.memmove(base+start,raw,len(raw))
            for ins in decoder.disasm(raw,preferred+start):
                if ins.mnemonic=="call":
                    if not ins.operands or ins.operands[0].type!=X86_OP_IMM:
                        raise ValueError("Unexpected indirect call in original sun fixture")
                    target=ins.operands[0].imm-preferred
                    if target not in stubs and target!=0xC1D220:
                        raise ValueError(f"Unexpected native dependency {target:x}")
                for operand in ins.operands:
                    if operand.type==X86_OP_MEM and operand.mem.base==X86_REG_RIP:
                        target=ins.address+ins.size+operand.mem.disp-preferred
                        if target==0x2BEA360: length=1024
                        else: length=16
                        if 0x2880000<=target<0x2C00000:
                            data=pe.get_data(target,length)
                            if len(data)!=length:raise ValueError("Missing native constant")
                            ct.memmove(base+target,data,length)
                        elif target not in (0x2FF4B78,0x30716E8,0x3EC2650,0x3EC262C,0x3EC2640):
                            raise ValueError(f"Unexpected native global dependency {target:x}")
        for rva,raw in stubs.items():ct.memmove(base+rva,raw,len(raw))
        code_pages={rva&~4095 for start,end in ranges for rva in range(start&~4095,end,4096)}
        code_pages.update(rva&~4095 for rva in stubs)
        for page in code_pages:
            old=ct.c_ulong()
            if not kernel.VirtualProtect(base+page,4096,0x20,ct.byref(old)):
                raise ct.WinError(ct.get_last_error())
        kernel.FlushInstructionCache(ct.c_void_p(-1),base,size)
        vector=(ct.c_float*4)()
        build=ct.CFUNCTYPE(ct.c_void_p,ct.c_void_p,ct.c_void_p,ct.c_float,ct.c_float)(base+0xC1D160)
        decode=ct.CFUNCTYPE(ct.c_float,ct.c_void_p,ct.c_void_p)(base+0xC1D220)
        reset=ct.CFUNCTYPE(None,ct.c_void_p)(base+0xC1D320)
        set_yaw=ct.CFUNCTYPE(None,ct.c_void_p,ct.c_float)(base+0xC1D4F0)
        set_pitch=ct.CFUNCTYPE(None,ct.c_void_p,ct.c_float)(base+0xC1D760)
        cases=[(-180,0),(0,0),(90,45),(-90,45),(179,89),(30,90)]
        random.seed(224)
        cases += [(random.uniform(-179,179),random.uniform(0,89)) for _ in range(300)]
        for yaw,pitch in cases:
            build(None,vector,yaw,pitch)
            y=math.radians(ct.c_float(yaw).value);p=math.radians(ct.c_float(pitch).value)
            expected=(math.sin(y)*math.cos(p),-math.sin(p),math.cos(y)*math.cos(p),math.sin(p))
            if any(abs(a-b)>2e-6 for a,b in zip(vector,expected)):
                raise AssertionError(("native direction differs",yaw,pitch,list(vector),expected))
            elevation=ct.c_float()
            azimuth=decode(vector,ct.byref(elevation))
            if pitch<89.5 and (abs(azimuth-yaw)>0.0001 or abs(elevation.value-pitch)>0.0005):
                # -180 and +180 are the same azimuth; native atan2 can select either.
                if not (abs(abs(azimuth-yaw)-360)<0.0001 and abs(elevation.value-pitch)<0.0005):
                    raise AssertionError("Native direction inverse differs")
        for yaw in (-999,-180,-67.25,0,63.5,180,999):
            set_yaw(None,yaw)
            actual=ct.c_float.from_address(base+0x3EC262C).value
            if actual!=max(-180,min(180,yaw)):raise AssertionError("Native azimuth clamp differs")
        for pitch in (-999,0,12.5,90,999):
            set_pitch(None,pitch)
            actual=ct.c_float.from_address(base+0x3EC2640).value
            if actual!=max(0,min(90,pitch)):raise AssertionError("Native altitude clamp differs")
        if ct.c_ubyte.from_address(base+0x3EC2650).value!=1:
            raise AssertionError("Native setters did not mark override")
        build(None,vector,72.5,23.75)
        original=bytes(vector)
        ct.memmove(base+0x3EC2660,original,16)
        reset(base+0x3EC2480)
        if ct.string_at(base+0x3EC2670,16)!=original:
            raise AssertionError("Native reset did not copy exact original direction")
        for rva,expected in ((0x3EC2628,72.5),(0x3EC263C,23.75)):
            values=struct.unpack("<4f",ct.string_at(base+rva,16))
            if any(abs(v-expected)>0.0001 for v in values[:3]) or values[3]!=0:
                raise AssertionError("Native reset smooth-value layout differs")
        print(json.dumps({"native_direction_cases":len(cases),"native_setter_clamps":12,
                          "native_reset_exact_vector":True,"game_process_access":False}))
    finally:kernel.VirtualFree(base,0,0x8000)


class NativeSunTests(unittest.TestCase):
    def test_supported_native_guards(self):verified_image()

    @unittest.skipUnless(sys.platform=="win32","Windows-only original-code fixture")
    def test_native_math_and_setters(self):
        result=subprocess.run([sys.executable,"-B",__file__,"--child"],capture_output=True,text=True,timeout=45)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertEqual(json.loads(result.stdout)["native_direction_cases"],306)


def observe():
    """Optional guarded read-only native observation; no synthetic input."""
    from test_native_photo_camera import layout as camera_layout, sample as camera_sample
    parser=argparse.ArgumentParser(description="Read current native Photo sun state without writes/calls/input")
    parser.add_argument("--observe",action="store_true",required=True)
    parser.add_argument("--pid",type=int,required=True)
    parser.add_argument("--output",type=Path)
    args=parser.parse_args()
    pe=verified_image(); offsets,camera_guards=camera_layout()
    process=ReadProcess(args.pid)
    try:
        modules=process.modules()
        images=[(base,size) for path,base,size in modules if path==GAME]
        if len(images)!=1 or images[0][1]!=pe.OPTIONAL_HEADER.SizeOfImage:
            raise ValueError("Loaded game module differs")
        base=images[0][0]
        for start,end in [(0xC1D4F0,0xC1D616),(0xC1D760,0xC1D85A),(0xC1D320,0xC1D3A0)]:
            if process.read(base+start,end-start)!=pe.get_data(start,end-start):
                raise ValueError("Loaded native sun method differs")
        for rva,raw in camera_guards:
            if process.read(base+rva,len(raw))!=raw:raise ValueError("Loaded camera guard differs")
        def sample():
            camera=camera_sample(process,base,offsets)
            def read(rva,fmt):return struct.unpack(fmt,process.read(base+rva,struct.calcsize(fmt)))
            data=int(camera["config"]["data"],16)
            limits=struct.unpack("<2f",process.read(data+0x604,8))
            return dict(camera=camera,yaw_track=read(0x3EC2628,"<4f"),pitch_track=read(0x3EC263C,"<4f"),
                        modified=read(0x3EC2650,"<B")[0],original=read(0x3EC2660,"<4f"),
                        edited=read(0x3EC2670,"<4f"),native_config_xyz=read(0x37ED400,"<3f"),
                        yaw_limits=[v*2 for v in limits],pitch_limits=[0,90])
        first=sample();second=sample()
        if first!=second or process.modules()!=modules:raise ValueError("Live sun state changed during read; retry")
        result=dict(pid=args.pid,base=hex(base),sha256=GAME_SHA256,native=second,
                    note="Read-only observation; no sun movement or shadow validation")
    finally:process.close()
    if args.output:
        target=args.output.resolve();target.relative_to(PROJECT.parent)
        with target.open("x",encoding="utf-8") as stream:json.dump(result,stream,indent=2,allow_nan=False)
    print(json.dumps(result,indent=2,allow_nan=False))


if __name__=="__main__":
    if "--child" in sys.argv:child()
    elif "--observe" in sys.argv:observe()
    else:unittest.main()
