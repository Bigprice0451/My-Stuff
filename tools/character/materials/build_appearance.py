"""Build a paired private body PAK from a retail copy, rigged streams and DDS inputs."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import numpy as np
from pak_build import Builder, align
from pak_material import Pak
from interaction_uv import InteractionAtlas, CollarAtlas
from retail_arms import RetailArms
from native_collar import RINGS, joined_head


def plus(loc, amount):
    return loc[0], loc[1]+amount


def resources(p):
    result = {}
    for page, (start, _) in enumerate(p.pages):
        for i in range(p.unpack("<H", start+18)[0]):
            row = start+20+i*16
            h = start+p.unpack("<I",row+8)[0]
            kind = p.string(start+p.unpack("<I",h+8)[0])
            result.setdefault(kind,[]).append((page,row,h))
    return result


def read_dds(path):
    data = path.read_bytes()
    if data[:4] != b"DDS " or struct.unpack_from("<I",data,4)[0]!=124:
        raise ValueError("Invalid DDS "+str(path))
    h,w = struct.unpack_from("<2I",data,12)
    mips, = struct.unpack_from("<I",data,28)
    fourcc = data[84:88]
    if fourcc == b"DX10":
        fmt,dim,cube,count,_ = struct.unpack_from("<5I",data,128)
        if (dim,cube,count)!=(3,0,1):
            raise ValueError("Expected a single 2D texture")
        pixels=data[148:]
    else:
        fmt = {b"DXT1":71,b"ATI1":80,b"BC4U":80,b"ATI2":83,b"BC5U":83}[fourcc]
        pixels=data[128:]
    block_bytes = {71:8,80:8,83:16,98:16}[fmt]
    expected=sum(((max(1,w>>i)+3)//4)*((max(1,h>>i)+3)//4)*block_bytes for i in range(mips))
    if mips != max(w,h).bit_length() or len(pixels)!=expected:
        raise ValueError("Invalid native mip chain "+str(path))
    return fmt,w,h,mips,pixels


def texture_upload(fmt, width, height, levels, pixels):
    """Lay out BC blocks as in the retail VRAM resource read by the GPU."""
    block_size = 8 if fmt in (71, 80) else 16
    result = bytearray()
    source = memoryview(pixels)
    cursor = 0
    for level in range(levels):
        row_bytes = ((max(1, width >> level) + 3) // 4) * block_size
        rows = (max(1, height >> level) + 3) // 4
        stride = align(row_bytes, 256)
        result.extend(bytes(align(len(result), 512) - len(result)))
        end = cursor + row_bytes * rows
        if stride == row_bytes:
            result.extend(source[cursor:end])
        else:
            padding = bytes(stride - row_bytes)
            for start in range(cursor, end, row_bytes):
                result.extend(source[start:start + row_bytes])
                result.extend(padding)
        cursor = end
    if cursor != len(source):
        raise ValueError("Unexpected DDS block count")
    return result


def material_resources(builder, files):
    p = builder.source
    items=resources(p)
    page,tex_row,tex_header=items["TEXTURE_TABLE"][0]
    vpage,vram_row,vram_header=items["VRAM_DESC_TABLE"][0]
    if page!=vpage:
        raise ValueError("Expected Chloe's retail texture tables to share a page")
    tex=tex_header+32
    n,=p.unpack("<I",tex)
    g=p.geometry()
    if p.unpack("<I",g+20)[0]!=n or p.unpack("<Q",vram_header+32)[0]!=n:
        raise ValueError("Texture registries disagree")
    entries = sorted(set(files.values()),key=lambda pair:pair[0])
    count = n+len(entries)
    tex_desc = builder.extend_array(p.pointer(g+64),n*40,len(entries)*40)
    hashes=builder.extend_array(p.pointer(tex+8),n*8,len(entries)*8)
    names=builder.extend_array(p.pointer(tex+16),n*8,len(entries)*8)
    # TEXTURE_TABLE and VRAM_DESC_TABLE have inline arrays. Keep each
    # resource directory entry on its original page, with a larger payload.
    def expanded(header, row, size, added):
        loc=builder.append(p.data[header:header+size]+bytes(added),page=page)
        builder.copy_links(header,size,loc)
        builder.move_references(header,size,loc)
        builder.write(loc,16,"<I",size-32+added)
        builder.write(builder.location(row),8,"<I",loc[1])
        return loc
    old_hashes=p.pointer(tex+8)
    old_names=p.pointer(tex+16)
    t=expanded(tex_header,tex_row,64+n*8,len(entries)*8)
    vr=expanded(vram_header,vram_row,40+n*8,len(entries)*8)
    builder.link(t,40,hashes)
    builder.link(t,48,names)
    builder.link(t,56,plus(t,64))
    builder.write(t,32,"<I",count)
    builder.write(vr,32,"<Q",count)
    login=items["PAK_LOGIN_TABLE"][0][2]+32
    matches=[]
    for i in range(p.unpack("<I",login)[0]):
        at=login+8+i*8
        if p.unpack("<2I",at)==builder.location(tex_header):
            matches.append(at)
    if len(matches)!=1 or struct.unpack_from("<II",builder.header,36)!=builder.location(vram_header):
        raise ValueError("Unexpected login table layout")
    builder.write(builder.location(matches[0]),0,"<2I",*t)
    struct.pack_into("<II",builder.header,36,*vr)
    original_ids={p.unpack("<Q",old_hashes+8*i)[0] for i in range(n)}
    if len(original_ids)!=n:
        raise ValueError("Nonunique retail texture IDs")
    template=p.pointer(p.pointer(tex+24))
    # This resource page contains individual new VRAM descriptors. Resource
    # header strings are page-relative (different from serialized pointers).
    rpage=builder.new_page(builder.owners[page],len(entries))
    blank=builder.append(b"\0",rpage)
    label=builder.append(b"VRAM_DESC\0",rpage)
    result={}
    for i,(digest,path) in enumerate(entries):
        if hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError("Texture digest mismatch "+str(path))
        fmt,w,h,mips,pixels=read_dds(path)
        uid=int.from_bytes(bytes.fromhex(digest)[:8],"little")
        if uid in original_ids:
            raise ValueError("Texture identity collision")
        original_ids.add(uid)
        name="art/objects/characters/chloe_g9/"+path.stem+".tga"
        resource=name+"/"+digest[:16].upper()
        full="z:/tllr/build/big4r/common/texture4/"+resource
        name_ref=builder.append((resource+".ndb\0").encode(),rpage)
        sampler_path=builder.append((name+"\0").encode(),rpage)
        full=full.encode()+b"\0"
        loc=builder.append(bytes(32)+p.data[template:template+80]+full,rpage)
        builder.write(loc,0,"<8I",blank[1],0,label[1],0,80+len(full),74565,74565,74565)
        builder.write((rpage,20+i*16),0,"<4I",blank[1],0,loc[1],74565)
        raw_offset=align(len(builder.raw),65536)
        builder.raw.extend(bytes(raw_offset-len(builder.raw)))
        upload=texture_upload(fmt,w,h,mips,pixels)
        builder.raw.extend(upload)
        allocation=align(len(upload),65536)
        builder.raw.extend(bytes(allocation-len(upload)))
        builder.write(loc,40,"<I",raw_offset)
        builder.write(loc,48,"<I",allocation)
        builder.write(loc,56,"<Q",uid)
        builder.write(loc,72,"<I",fmt)
        builder.write(loc,80,"<III",mips,w,h)
        path_ref=plus(loc,112)
        builder.link(loc,104,path_ref)
        offset=(n+i)*8
        builder.write(hashes,offset,"<Q",uid)
        builder.link(names,offset,name_ref)
        builder.link(t,64+offset,plus(loc,32))
        builder.link(vr,40+offset,loc)
        desc=plus(tex_desc,(n+i)*40)
        builder.link(desc,0,path_ref)
        builder.write(desc,8,"<Q",uid)
        result[digest]=(desc,sampler_path,n+i)
    builder.write(builder.location(g),20,"<I",count)
    return result


FACE_SURFACES={"Native Head","Skin Transition","G9 Head"}


FITTED_COLLAR = "Fitted Collar"
# The retail arm permutation has no animated wrinkle sampler. Both sides
# of the fitted collar use it, including its AO and tangent normal packing.
ARM_SLOTS = {
    "g_tNdFetchBaseColor01Map": "g_tNdFetchBaseColor01Map",
    "g_tNdFetchBaseColor02Map": "g_tNdFetchBaseColor02Map",
    "g_tNdFetchPack_AO_NR_01Map": "g_tNdFetchPack_AO_ANR_01Map",
    "g_tNdFetchNormal02Map": "g_tNdFetchNormal02Map",
    "g_tNdFetchSkinSweat04Map": "g_tNdFetchCWetnessMask04Map",
    "g_tNdFetchPack_BL03_BL05Map": "g_tNdFetchLinearBlend03Map",
    **{name: name for name in ("g_tNdFetchspecularMask04Map", "g_tNdFetchDirtMask04Map",
                               "g_tNdFetchMudMask04Map", "g_tNdFetchBruiseBlend02Map",
                               "g_tNdFetchNailIBLThicknessMap")},
}


def skin_bindings(name, profile):
    slots = {dest: profile["slots"][source] for dest, source in ARM_SLOTS.items()}
    if name in ("Body", "Arms", FITTED_COLLAR):
        slots["g_tNdFetchPack_AO_NR_01Map"] = profile["exposed_skin_pack"]
    return slots


def section_stream(pak, streams, folder, section):
    data = joined_head(pak, streams, folder, section)
    return {"data": data, "vertices": len(data["position"]) // 12, "indices": len(data["indices"]) // 2}


def shaders(b, profiles, textures):
    p=b.source
    g=p.geometry()
    old=p.pointer(g+72)
    count=p.unpack("<I",g+24)[0]
    face=p.pointer(p.pointer(g+40)+8*176+80)
    if p.material(face)["name"].split(":")[0].split("/")[-1]!="head":
        raise ValueError("Expected the retail face shader")
    new=b.extend_array(old,count*208,len(profiles)*208)
    result={"Native Head":(plus(new,face-old),(face-old)//208)}
    tex_start=p.pointer(g+64)
    # The texture descriptor array was moved earlier. Preserve the updated
    # references when cloning any of the face material's original slot rows.
    arms=p.pointer(p.pointer(g+40)+9*176+80)
    if p.material(arms)["name"].split(":")[0].split("/")[-1]!="chloe-arms":
        raise ValueError("Expected the retail exposed arm skin")
    geometry=b.location(g)
    target_page=b.links[geometry[0],geometry[1]+64]
    target_offset=struct.unpack_from("<Q",b.pages[geometry[0]],geometry[1]+64)[0]
    for i,(name,profile) in enumerate(profiles.items(),count):
        parent=arms
        slots=skin_bindings(name,profile)
        new_tex=p.pointer(parent+40)
        n=p.unpack("<I",parent+64)[0]
        shader=plus(new,i*208)
        b.pages[shader[0]][shader[1]:shader[1]+208]=p.data[parent:parent+208]
        b.copy_links(parent,208,shader)
        slot_table=b.clone(new_tex,n*40)
        b.link(shader,40,slot_table)
        assigned=set()
        for j in range(n):
            src=new_tex+j*40
            key=p.string(p.pointer(src))
            if key in slots:
                desc,path,ordinal=textures[slots[key]["sha256"]]
                b.link(slot_table,j*40+8,path)
                b.link(slot_table,j*40+16,desc)
                b.write(slot_table,j*40+24,"<I",ordinal)
                assigned.add(key)
            else:
                b.link(slot_table,j*40+16,(target_page,target_offset+p.pointer(src+16)-tex_start))
        if assigned!=set(slots):
            raise ValueError("Native shader lacks requested inputs")
        result[name]=(shader,i)
    b.write(geometry,24,"<I",count+len(profiles))
    return result


def face_normal_fans(b, indices, count):
    # Native facial normals are recalculated during expressions. Each record
    # gives the neighbors in winding order, with a repeated first neighbor
    # for a closed fan and an open end along a UV or material boundary.
    incident=[[] for _ in range(count)]
    for a,c,d in np.frombuffer(indices,"<u2").reshape(-1,3).tolist():
        if len({a,c,d})==3:
            incident[a].append((c,d))
            incident[c].append((d,a))
            incident[d].append((a,c))
    neighbors=[]
    starts=[]
    lengths=[]
    for vertex,edges in enumerate(incident):
        forward=dict(edges)
        if not edges:
            raise ValueError("Face vertex missing its triangle fan")
        chains=[]
        while forward:
            ends=set(forward.values())
            first=next((v for v in forward if v not in ends),next(iter(forward)))
            chain=[first]
            while chain[-1] in forward:
                chain.append(forward.pop(chain[-1]))
            chains.append(chain)
        best=max(chains,key=len)
        starts.append(len(neighbors))
        lengths.append(len(best))
        neighbors.extend(best)
    if len(neighbors)>65535:
        raise ValueError("Split the face mesh before encoding the native normal fan offsets")
    desc=b.append(struct.pack("<II",count,len(neighbors))+bytes(32))
    for i,values in enumerate((neighbors,lengths,starts,np.ones(count))):
        b.link(desc,8+8*i,b.append(np.array(values,dtype="<u2").tobytes()))
    return desc


def game_tangents(src):
    """Retail semantic 3 stores increasing U and the inverse bitangent sign."""
    pos=src["position"].view("<f4").reshape(-1,3).astype(float)
    uv=src["uv"].view("<f2").reshape(-1,2).astype(float)
    norm=src["normal"].view("i1").reshape(-1,4)[:,:3]/127.
    norm/=np.maximum(np.linalg.norm(norm,axis=1)[:,None],1e-8)
    tri=src["indices"].view("<u2").reshape(-1,3)
    e=pos[tri[:,1:]]-pos[tri[:,:1]]
    u=uv[tri[:,1:]]-uv[tri[:,:1]]
    keep=np.abs(np.linalg.det(u))>1e-10
    basis=np.linalg.solve(u[keep],e[keep])
    basis/=np.maximum(np.linalg.norm(basis,axis=2)[:,:,None],1e-10)
    basis*=np.linalg.norm(np.cross(e[keep,0],e[keep,1]),axis=1)[:,None,None]
    sums=np.zeros((len(pos),2,3))
    for corner in range(3):
        np.add.at(sums,tri[keep,corner],basis)
    tangent=sums[:,0]-norm*np.sum(norm*sums[:,0],axis=1)[:,None]
    length=np.linalg.norm(tangent,axis=1)
    bad=length<1e-12
    axis=np.eye(3)[np.abs(norm[bad]).argmin(1)]
    tangent[bad]=np.cross(norm[bad],axis)
    tangent/=np.maximum(np.linalg.norm(tangent,axis=1)[:,None],1e-10)
    sign=np.where(np.sum(np.cross(norm,tangent)*sums[:,1],axis=1)>=0,-1,1)
    return np.rint(127*np.column_stack((tangent,sign))).astype("i1").tobytes()


def boot_leg_indices(src):
    # The retail boot surrounds the fitted ankle here at every LOD. Keep a
    # short overlap under the cuff so animation never opens a horizontal gap.
    tri=src["indices"].view("<u2").reshape(-1,3)
    y=src["position"].view("<f4").reshape(-1,3)[:,1]
    keep=y[tri].max(axis=1)>.125
    if keep.all() or not keep.any():
        raise ValueError("Fitted leg has no usable boot overlap")
    return tri[keep].tobytes()


def meshes(b, streams, folder, materials, template_index=8, collar=None):
    p=b.source
    g=p.geometry()
    old=p.pointer(g+40)
    count,levels=p.unpack("<2I",g+8)
    template=old+template_index*176
    atlas=InteractionAtlas(p,template_index==11)
    part_count=len(streams)+int("Legs" in streams)
    new=b.extend_array(old,count*176,part_count*176)
    for j,(name,info) in enumerate(streams.items(),count):
        loc=plus(new,j*176)
        b.pages[loc[0]][loc[1]:loc[1]+176]=p.data[template:template+176]
        b.copy_links(template,176,loc)
        src=info["data"] if "data" in info else np.load(folder/info["file"])
        if name=="Arms":
            src=RetailArms(p).elbow_weights(src)
        label="chloe|geometry_grp|chloe_g9|"+name.replace(" ","_")+"|skin"
        b.link(loc,8,b.append(label.encode()+b"\0"))
        verts=info["vertices"]
        indices=src["indices"].tobytes()
        weights=src["weights"].tobytes()
        influences=src["influences"].tobytes()
        if len(influences)!=verts*8 or len(indices)!=info["indices"]*2 or np.frombuffer(indices,"<u2").max()>=verts:
            raise ValueError("Wrong index buffer or joint map length")
        b.write(loc,36,"<II",verts,info["indices"])
        b.link(loc,72,b.append(indices,owner=b.stream_owner))
        shader,index=materials[name]
        b.link(loc,80,shader)
        b.write(loc,88,"<I",index)
        skin=b.clone(p.pointer(template+104),32)
        limits=np.frombuffer(influences,dtype="<u4")[::2]
        b.write(skin,4,"<I",len(weights)//4)
        b.write(skin,12,"<HH",int(limits.min()),int(limits.max()))
        b.link(skin,16,b.append(influences,owner=b.stream_owner))
        b.link(skin,24,b.append(weights,owner=b.stream_owner))
        b.link(loc,104,skin)
        if template+136 in p.links:
            b.link(loc,136,face_normal_fans(b,indices,verts))
        desc=p.pointer(template+56)
        streams_copy=b.clone(desc,5*24)
        b.link(loc,56,streams_copy)
        for k,(channel,semantic) in enumerate((("position",0),("uv",1),("normal",2),("bitangent",3),("uv",11))):
            if p.data[p.pointer(desc+24*k+8)]!=semantic:
                raise ValueError("Unexpected native vertex stream layout")
            payload=atlas.encode(src["position"]) if semantic==11 else src[channel].tobytes()
            if semantic==11 and name==FITTED_COLLAR:
                payload=collar.head.encode(src["position"])
            if semantic==11 and collar is not None and name in ("Body","Arms"):
                payload=collar.blend(src["position"],payload)
            if semantic==3:
                payload=game_tangents(src)
            b.write(streams_copy,24*k+4,"<I",len(payload))
            b.link(streams_copy,24*k+16,b.append(payload,owner=b.stream_owner))
    if "Legs" in streams:
        # Share all vertex buffers, skinning data, material and bounds with
        # the bare legs. Only the index buffer changes under the boots.
        original=plus(new,(count+list(streams).index("Legs"))*176)
        clipped=plus(new,(count+len(streams))*176)
        page,at=original
        b.pages[page][clipped[1]:clipped[1]+176]=b.pages[page][at:at+176]
        for (owner,offset),target in list(b.links.items()):
            if owner==page and at<=offset<at+176:
                b.links[page,clipped[1]+offset-at]=target
        subset=boot_leg_indices(np.load(folder/streams["Legs"]["file"]))
        b.link(clipped,8,b.append(b"chloe|geometry_grp|chloe_g9|Boot_Legs|skin\0"))
        b.link(clipped,72,b.append(subset,owner=b.stream_owner))
        b.write(clipped,40,"<I",len(subset)//2)
    b.write(b.location(g),8,"<I",count+part_count)
    for i in range(levels):
        lod=p.pointer(p.pointer(g+48)+i*8)
        n=p.unpack("<I",lod+4)[0]
        old_entries=p.pointer(lod+24)
        if n+part_count>64:raise ValueError("Appearance exceeds the native visibility mask")
        entries=b.extend_array(old_entries,n*16,part_count*16)
        for j in range(n):
            idx=p.unpack("<I",old_entries+j*16+8)[0]
            b.link(entries,j*16,plus(new,idx*176))
        for j in range(part_count):
            b.link(entries,(n+j)*16,plus(new,(count+j)*176))
            b.write(entries,(n+j)*16+8,"<II",count+j,0)
        b.write(b.location(lod),4,"<I",n+part_count)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for k in ("original","streams","profiles","output"):
        parser.add_argument(k,type=Path)
    parser.add_argument("--head", action="store_true",
                        help="Build the companion head group, keeping hair, eyes and mouth shared")
    a=parser.parse_args()
    if a.original.resolve()==a.output.resolve():
        raise ValueError("Supply a separate workspace output")
    streams=json.loads((a.streams/"streams.json").read_text())
    profiles=json.loads(a.profiles.read_text())
    if set(streams)!=(set(profiles)-{FITTED_COLLAR})|{"Native Head"}:raise ValueError("Surface registries disagree")
    b=Builder(a.original)
    if a.head:
        if a.original.name.lower()!="chloe-head.pak":raise ValueError("Expected retail head PAK")
        face_index=11
        g=b.source.geometry()
        face_shader=b.source.pointer(b.source.pointer(g+40)+face_index*176+80)
        index=(face_shader-b.source.pointer(g+72))//208
        materials={"Native Head":(b.location(face_shader),index)}
        streams={"Native Head":section_stream(b.source,streams,a.streams,"face")}
        meshes(b,streams,a.streams,materials,face_index)
        files={}
    else:
        if a.original.name.lower()!="chloe.pak":raise ValueError("Expected retail body PAK")
        collar=CollarAtlas(InteractionAtlas(Pak(a.original.with_name("chloe-head.pak")),True),a.streams,streams)
        neck=section_stream(Pak(a.original.with_name("chloe-head.pak")),streams,a.streams,"collar")
        streams={k:v for k,v in streams.items() if k not in FACE_SURFACES}
        streams[FITTED_COLLAR]=neck
        profiles={k:v for k,v in profiles.items() if k in streams}
        files={v["sha256"]:(v["sha256"],Path(v["file"])) for name,s in profiles.items() for v in skin_bindings(name,s).values()}
        textures=material_resources(b,files)
        materials=shaders(b,profiles,textures)
        meshes(b,streams,a.streams,materials,template_index=9,collar=collar)
    a.output.parent.mkdir(exist_ok=True,parents=True)
    stage=a.output.with_suffix(".building")
    try:
        b.save(stage)
        stage.replace(a.output)
    finally:
        stage.unlink(missing_ok=True)
    print("Wrote",a.output,len(b.pages),"pages,",len(files),"private textures")


if __name__=="__main__":
    main()
