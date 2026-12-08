"""Export Chloe's named skinning joint indices from her retail base PAK."""
import argparse
import json
from pathlib import Path
from pak_material import Pak
from build_appearance import resources


def names(path):
    p=Pak(path)
    entries=resources(p)["JOINT_HIERARCHY"]
    if len(entries)!=1:raise ValueError("Expected Chloe's base hierarchy")
    _,_,header=entries[0]
    desc=header+32
    count=p.unpack("<I",desc+20)[0]
    table=p.pointer(desc+56)
    if count!=651:raise ValueError("Unsupported Chloe skeleton")
    return [p.string(p.pointer(table+i*16+8)) for i in range(count)]


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pak",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    args.output.write_text(json.dumps({"names":names(args.pak)},indent=2)+"\n")
