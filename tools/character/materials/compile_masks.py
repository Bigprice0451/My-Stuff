"""Encode the authored masks and check every DDS mip chain before publishing its bindings."""
import argparse
import hashlib
import json
import struct
import subprocess
from pathlib import Path

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory",type=Path)
    parser.add_argument("texconv",type=Path)
    args=parser.parse_args()
    root=args.directory.resolve()
    manifest=root/"body-mask-bindings.json"
    profile=json.loads(manifest.read_text())
    target=root/"dds"
    target.mkdir(exist_ok=True)
    maps=[entry for s in profile["surfaces"].values() for entry in s["maps"].values()]
    files=sorted({root/entry["file"] for entry in maps})
    subprocess.run([str(args.texconv),"-f","BC4_UNORM","-m","0","-y","-o",str(target),*map(str,files)],check=True)
    resolution=profile["resolution"]
    digests={}
    for src in files:
        dest=target/(src.stem+".dds")
        data=dest.read_bytes()
        if data[:4]!=b"DDS " or struct.unpack_from("<II",data,12)!=(resolution,resolution):
            raise ValueError(f"Wrong DDS dimensions: {dest}")
        if struct.unpack_from("<I",data,28)[0]!=resolution.bit_length():
            raise ValueError(f"Incomplete mip chain: {dest}")
        fourcc=data[84:88]
        if fourcc==b"DX10":
            if struct.unpack_from("<I",data,128)[0]!=80:raise ValueError("Expected BC4_UNORM")
            header=148
        elif fourcc in (b"ATI1",b"BC4U"):header=128
        else:raise ValueError(f"Expected BC4_UNORM: {dest}")
        expected=sum(((max(1,resolution>>i)+3)//4)**2*8 for i in range(resolution.bit_length()))
        if len(data)!=header+expected:raise ValueError(f"Unexpected DDS payload size: {dest}")
        digests[src.name]=hashlib.sha256(data).hexdigest()
    for entry in maps:
        src=root/entry["file"]
        if hashlib.sha256(src.read_bytes()).hexdigest()!=entry["sha256"]:
            raise ValueError(f"Mask has changed since baking: {src}")
        entry["dds"]="dds/"+src.stem+".dds"
        entry["dds_sha256"]=digests[src.name]
    partial=manifest.with_suffix(".new")
    partial.write_text(json.dumps(profile,indent=2)+"\n")
    partial.replace(manifest)
    print(f"Verified {len(files)} linear BC4 textures with full mip chains.")

if __name__=="__main__":
    main()
