"""Read a built native package independently and compare it to the retail input."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import numpy as np
from pak_material import Pak
from native_collar import joined_head
from build_appearance import read_dds, resources, skin_bindings, FACE_SURFACES, FITTED_COLLAR, section_stream


def check(original, output, streams, profiles):
    p, b = Pak(original), Pak(output)
    g, bg = p.geometry(), b.geometry()
    table, base = p.pointer(g+40), b.pointer(bg+40)
    count, levels = p.unpack("<II",g+8)
    total, new_levels = b.unpack("<II",bg+8)
    parts=len(streams)+int("Legs" in streams)
    if (total,new_levels)!=(count+parts,levels):
        raise ValueError("Incorrect geometry counts")
    original_shader, current_shader = p.pointer(g+72), b.pointer(bg+72)
    for i in range(count):
        a, c=table+176*i, base+176*i
        if (p.string(p.pointer(a+8))!=b.string(b.pointer(c+8)) or
            p.unpack("<4I",a+36)!=b.unpack("<4I",c+36) or
            p.pointer(a+80)-original_shader!=b.pointer(c+80)-current_shader or
            p.material(p.pointer(a+80))!=b.material(b.pointer(c+80))):
            raise ValueError(f"Stock submesh or its material changed at index {i}")
        for slot in (56,72,104):
            if p.unpack("<Q",a+slot)!=b.unpack("<Q",c+slot) or p.links.get(a+slot)!=b.links.get(c+slot):
                raise ValueError("A stock vertex, index or joint buffer moved")
    face=p.find_material("head")
    is_body=original.name.lower()=="chloe.pak"
    arms=p.find_material("chloe-arms") if is_body else None
    ids={}
    for j,(name,info) in enumerate(streams.items(),count):
        m=base+j*176
        if (b.string(b.pointer(m+8)).split("|")[-2]!=name.replace(" ","_") or
            b.unpack("<II",m+36)!=(info["vertices"],info["indices"])):
            raise ValueError("Unexpected native part "+name)
        native=arms if is_body else face
        shader=b.material(b.pointer(m+80))
        expected_params=native["parameters"].copy()
        if shader["parameters"]!=expected_params or shader["shader"]!=native["shader"] or shader["name"]!=native["name"]:
            raise ValueError("Changed retail lighting controls")
        overrides=skin_bindings(name,profiles[name]) if is_body else {}
        shader_address=b.pointer(m+80)
        if is_body:
            # Independent release check: a face/cloth shader can read the
            # actor-wide garment atlas even with zero-valued expression maps.
            flags = {b.string(b.pointer(b.pointer(shader_address+16)+8*k))
                     for k in range(b.unpack("<I",shader_address+56)[0])}
            if any("WRINKLE" in flag for flag in flags) or any("Wrinkle" in k for k in shader["textures"]):
                raise ValueError("Fitted skin reads wrinkle normals or shadows: "+name)
        rows=b.pointer(shader_address+40)
        for ordinal in range(b.unpack("<I",shader_address+64)[0]):
            row=rows+40*ordinal
            index=b.unpack("<I",row+24)[0]
            if index>=b.unpack("<I",bg+20)[0] or b.pointer(row+16)!=b.pointer(bg+64)+index*40:
                raise ValueError("Renderer texture index disagrees with the descriptor on "+name)
        streams_address=b.pointer(m+56)
        channel={}
        for j in range(b.unpack("<I",m+44)[0]):
            row=streams_address+24*j
            semantic=b.data[b.pointer(row+8)]
            if semantic in (1,11):
                channel[semantic]=np.frombuffer(b.data,"<f2",info["vertices"]*2,b.pointer(row+16)).reshape(-1,2)
        if np.array_equal(channel[1],channel[11]) or not np.isfinite(channel[11]).all() or np.any((channel[11]<0)|(channel[11]>1)):
            raise ValueError("Missing or invalid separate interaction atlas on "+name)
        for slot,retail in native["textures"].items():
            sample=shader["textures"][slot]
            if slot in overrides:
                entry=overrides[slot]
                uid=int.from_bytes(bytes.fromhex(entry["sha256"])[:8],"little")
                if sample["hash"]!=str(uid):
                    raise ValueError(f"Missing authored texture on {name}/{slot}")
                ids[uid]=Path(entry["file"])
            elif sample!=retail:
                raise ValueError("A shared game texture changed: "+slot)
        skin=b.pointer(m+104)
        joints=np.frombuffer(b.data,"<u4",b.unpack("<I",skin+4)[0],b.pointer(skin+24))
        weights=np.frombuffer(b.data,"<u4",info["vertices"]*2,b.pointer(skin+16)).reshape(-1,2)
        if int(weights[-1,0]+weights[-1,1]//4)!=len(joints) or np.any(weights[:,0]<1) or np.any(weights[:,0]>8):
            raise ValueError("Malformed native joint weights")
        # Outer upper/lower, main and inner correctives on both retail elbows.
        if name=="Arms" and not {212,214,223,224,239,241,254,255}.issubset(set(joints>>22)):
            raise ValueError("Missing a retail elbow corrective on the fitted arms")
        totals=np.add.reduceat((joints&0x3fffff).astype("i8"),weights[:,1]//4)
        if np.any(totals!=0x3fffff) or np.max(joints>>22)>=651:
            raise ValueError("A packed joint or its normalization is incorrect")
    if is_body:
        full=base+(count+list(streams).index("Legs"))*176
        boot=base+(total-1)*176
        if b.string(b.pointer(boot+8))!="chloe|geometry_grp|chloe_g9|Boot_Legs|skin" or any(
                b.pointer(full+k)!=b.pointer(boot+k) for k in (56,80,104)):
            raise ValueError("Boot legs lost their shared skin or vertex data")
        triangles=np.frombuffer(b.data,"<u2",b.unpack("<I",full+40)[0],b.pointer(full+72)).reshape(-1,3)
        xyz=np.frombuffer(b.data,"<f4",3*b.unpack("<I",full+36)[0],b.pointer(b.pointer(full+56)+16)).reshape(-1,3)
        cropped=np.frombuffer(b.data,"<u2",b.unpack("<I",boot+40)[0],b.pointer(boot+72)).reshape(-1,3)
        if not 0<len(cropped)<len(triangles) or not np.array_equal(cropped,triangles[xyz[triangles,1].max(1)>.125]):
            raise ValueError("Boot legs retain toes or lost visible leg triangles")
    for level in range(levels):
        a=p.pointer(p.pointer(g+48)+8*level)
        c=b.pointer(b.pointer(bg+48)+8*level)
        n=p.unpack("<I",a+4)[0]
        if b.unpack("<I",c+4)[0]!=n+parts:
            raise ValueError("Missing alternate LOD")
        for j in range(n+parts):
            entry=b.pointer(c+24)+16*j
            expected=p.unpack("<I",p.pointer(a+24)+j*16+8)[0] if j<n else count+j-n
            if b.unpack("<I",entry+8)[0]!=expected or b.pointer(entry)!=base+expected*176:
                raise ValueError("LOD index and descriptor disagree")
    registry=resources(b)
    tt=registry["TEXTURE_TABLE"][0][2]+32
    vt=registry["VRAM_DESC_TABLE"][0][2]+32
    registered={c[2] for c in registry["VRAM_DESC"]}
    if vt-32!=b.pages[b.unpack("<I",36)[0]][0]+b.unpack("<I",40)[0]:
        raise ValueError("VRAM root changed independently of its resource")
    num=b.unpack("<I",tt)[0]
    if num!=b.unpack("<I",bg+20)[0] or num!=b.unpack("<Q",vt)[0] or len(registered)!=num:
        raise ValueError("Texture registry count mismatch")
    headers={b.pointer(vt+8+i*8) for i in range(num)}
    if registered!=headers:
        raise ValueError("Missing registered VRAM resource")
    seen=set()
    raw_start=sum(b.pages[-1])
    for i in range(num):
        v=b.pointer(b.pointer(tt+24)+i*8)
        uid=b.unpack("<Q",v+24)[0]
        if (v-32 not in registered or uid!=b.unpack("<Q",b.pointer(tt+8)+8*i)[0] or
            uid!=b.unpack("<Q",b.pointer(bg+64)+40*i+8)[0]):
            raise ValueError("Resource identity changed between texture registries")
        if uid in ids:
            fmt,w,h,mips,data=read_dds(ids[uid])
            begin=raw_start+b.unpack("<I",v+8)[0]
            if (b.unpack("<I",v+40)[0]!=fmt or b.unpack("<3I",v+48)!=(mips,w,h)):
                raise ValueError("Changed mip chain in "+str(ids[uid]))
            # Read the final PAK through the retail upload layout. Comparing
            # a contiguous copy of the DDS previously accepted scrambled mips.
            cursor = 0
            packed = memoryview(b.data)
            source = memoryview(data)
            offset = 0
            for level in range(mips):
                row_bytes = ((max(1, w >> level) + 3) // 4) * (8 if fmt in (71, 80) else 16)
                rows = (max(1, h >> level) + 3) // 4
                pitch = (row_bytes + 255) & ~255
                offset = (offset + 511) & ~511
                for row in range(rows):
                    start = begin + offset + pitch * row
                    if packed[start:start+row_bytes] != source[cursor:cursor+row_bytes]:
                        raise ValueError(f"Invalid renderer row on {ids[uid].name}, mip {level}, row {row}")
                    cursor += row_bytes
                offset += pitch * rows
            if cursor != len(data) or (offset + 65535) // 65536 * 65536 != b.unpack("<I", v+16)[0]:
                raise ValueError("Invalid texture allocation on " + str(ids[uid]))
            seen.add(uid)
    if seen!=set(ids):
        raise ValueError("A shader references a missing DDS")
    return {"original_submeshes":count,"alternate_submeshes":parts,"lod_levels":levels,
            "embedded_textures_checked":len(seen),"sha256":hashlib.sha256(b.data).hexdigest()}


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for k in ("original","built","streams","profiles","report"):
        parser.add_argument(k,type=Path)
    args=parser.parse_args()
    streams=json.loads(args.streams.read_text())
    profiles=json.loads(args.profiles.read_text())
    if args.original.name.lower()=="chloe-head.pak":
        expected=joined_head(Pak(args.original),streams,args.streams.parent,"face")
        streams={"Native Head":{"vertices":len(expected["position"])//12,"indices":len(expected["indices"])//2}}
        built=Pak(args.built)
        geom=built.geometry()
        last=built.pointer(geom+40)+176*(built.unpack("<I",geom+8)[0]-1)
        rows=built.pointer(last+56)
        for ordinal,key in ((0,"position"),(1,"uv")):
            data=expected[key].tobytes()
            offset=built.pointer(rows+24*ordinal+16)
            if built.data[offset:offset+len(data)]!=data:
                raise ValueError("Retail collar projection differs in the packaged head")
        profiles={}
    else:
        neck=section_stream(Pak(args.original.with_name("chloe-head.pak")),streams,args.streams.parent,"collar")
        streams={k:v for k,v in streams.items() if k not in FACE_SURFACES}
        streams[FITTED_COLLAR]=neck
    result=check(args.original,args.built,streams,profiles)
    args.report.write_text(json.dumps(result,indent=2)+"\n")
    print(result)
