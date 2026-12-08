"""Verify exact native guards; optional read-only live lens/location observation.

No game functions, process writes, input, injection or save-file access. The
runtime C++ fixture separately tests stores in a synthetic private allocation.
"""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import struct
import sys

PROJECT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT.parent / "PoseLibrary"))
from read_photo_runtime import GAME, GAME_SHA256, ReadProcess, SnapshotError, sha, pe_info


def layout():
    source = (PROJECT / "src/native_photo_camera.hpp").read_text(encoding="utf-8")
    constants = {name: int(value, 16) for name, value in re.findall(
        r"inline constexpr (?:std::size_t|std::uintptr_t) (\w+) = (0x[0-9A-Fa-f]+);", source)}
    guards = []
    for rva, values, size in re.findall(r"\{(0x[0-9A-Fa-f]+),\{([^}]+)\},(\d+)\}", source):
        raw = bytes(int(v, 16) for v in re.findall(r"0x[0-9A-Fa-f]+", values))
        if len(raw) != int(size):
            raise SnapshotError("Header guard byte count differs")
        guards.append((int(rva, 16), raw))
    if len(guards) != 15 or len(constants) != 8:
        raise SnapshotError("Unexpected runtime layout format; update this explicit parser")
    return constants, guards


def file_slice(raw, info, rva, size):
    for section in info["sections"]:
        if section["rva"] <= rva and rva+size <= section["rva"]+section["size"]:
            start=section["offset"]+rva-section["rva"]
            return raw[start:start+size]
    raise SnapshotError("Guard outside file-backed image")


def sample(process, base, offsets):
    def read(address, fmt):
        values=struct.unpack(fmt,process.read(address,struct.calcsize(fmt)))
        return values[0] if len(values)==1 else values
    if read(base+offsets["active"], "<B") != 1:
        raise SnapshotError("Native Photo Mode is inactive")
    manager=read(base+offsets["level_manager"],"<Q")
    level=read(manager+0x170,"<Q")
    stage=read(manager+0x178,"<i")
    name_pointer=read(level,"<Q")
    name_id=read(level+8,"<I")
    name=bytearray()
    for index in range(256):
        value=read(name_pointer+index,"<B")
        if not value: break
        if not 0x21 <= value <= 0x7e: raise SnapshotError("Invalid native level identifier")
        name.append(value)
    else: raise SnapshotError("Unterminated native level identifier")
    if not name: raise SnapshotError("Empty native level identifier")
    data,resource,generation,config_id=read(base+offsets["config_ref"],"<QQII")
    if read(resource+0x58,"<I") != generation:
        raise SnapshotError("Stale native config asset reference")
    fov=read(base+offsets["fov"],"<4f")
    roll=read(base+offsets["roll"],"<4f")
    minimum,configured_max=read(data+0x5f4,"<2f")
    flags={key:read(base+offsets["photo"]+offset,"<B")
           for key,offset in (("limited",0x561),("free_camera",0x84),("free_fov",0x95),
                              ("camera_enabled",0x85),("fov_enabled",0x96))}
    maximum=configured_max if not flags["limited"] and flags["free_camera"] and flags["free_fov"] else fov[2]
    return dict(level_set=name.decode("ascii"), level_manager=hex(manager),level=hex(level),
                name_pointer=hex(name_pointer),name_id=f"{name_id:08X}",stage=stage,
                fov=dict(zip(("current","target","entry_default","velocity"),fov)),
                roll=dict(zip(("current","target","entry_default","velocity"),roll)),
                projection_fov=read(base+offsets["projection_fov"],"<f"),
                owns_projection=not flags["limited"] and bool(flags["camera_enabled"]) and bool(flags["fov_enabled"]),
                minimum_fov=minimum,maximum_fov=maximum,configured_maximum_fov=configured_max,
                flags=flags,config=dict(data=hex(data),resource=hex(resource),generation=generation,name_id=f"{config_id:08X}"))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid",type=int)
    parser.add_argument("--output",type=Path)
    args=parser.parse_args()
    offsets,guards=layout()
    if sha(GAME) != GAME_SHA256: raise SnapshotError("Unsupported exact game hash")
    raw=GAME.read_bytes(); info=pe_info(raw)
    if offsets["image_size"] != info["image_size"]: raise SnapshotError("Image size differs")
    for rva,guard in guards:
        if file_slice(raw,info,rva,len(guard)) != guard:
            raise SnapshotError(f"Native source guard differs at {rva:#x}")
    result=dict(game_sha256=GAME_SHA256,static_guards=len(guards),utc=datetime.now(timezone.utc).isoformat())
    if args.pid:
        process=ReadProcess(args.pid)
        try:
            modules=process.modules()
            matches=[(base,size) for path,base,size in modules if path==GAME]
            if len(matches)!=1 or matches[0][1]!=offsets["image_size"]:
                raise SnapshotError("Wrong loaded game image")
            base=matches[0][0]
            for rva,guard in guards:
                if process.read(base+rva,len(guard)) != guard:
                    raise SnapshotError(f"Loaded instruction guard differs at {rva:#x}")
            first=sample(process,base,offsets);second=sample(process,base,offsets)
            if first!=second or process.modules()!=modules:
                raise SnapshotError("Live camera/location changed during observation; retry read-only")
            result.update(pid=args.pid,base=hex(base),native=second)
        finally: process.close()
    if args.output:
        target=args.output.resolve();target.relative_to(PROJECT.parent)
        with target.open("x",encoding="utf-8") as stream:
            json.dump(result,stream,indent=2,allow_nan=False);stream.write("\n")
    print(json.dumps(result,indent=2,allow_nan=False))


if __name__=="__main__": main()
