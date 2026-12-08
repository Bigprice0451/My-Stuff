"""Read the packed head and body and measure skin continuity at their shared vertices."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image
from pak_material import Pak
from author_skin import COLOR, sample, unit


def part(pak, name):
    table=pak.pointer(pak.geometry()+40)
    for i in range(pak.unpack("<I",pak.geometry()+8)[0]):
        mesh=table+i*176
        if pak.string(pak.pointer(mesh+8)).endswith("|chloe_g9|"+name+"|skin"):
            break
    else:
        raise ValueError("Missing fitted part "+name)
    count=pak.unpack("<I",mesh+36)[0]
    rows=pak.pointer(mesh+56)
    channels={}
    for i in range(pak.unpack("<I",mesh+44)[0]):
        row=rows+i*24
        key=pak.data[pak.pointer(row+8)]
        if key in (0,1,2,3,11):
            dtype,width={0:("<f4",3),1:("<f2",2),2:("i1",4),3:("i1",4),11:("<f2",2)}[key]
            channels[key]=np.frombuffer(pak.data,dtype,count*width,pak.pointer(row+16)).reshape(-1,width).copy()
    drawn,indices=np.unique(np.frombuffer(pak.data,"<u2",pak.unpack("<I",mesh+40)[0],pak.pointer(mesh+72)),return_inverse=True)
    selected={key:value[drawn] for key,value in channels.items()}
    skin=pak.pointer(mesh+104)
    influences=np.frombuffer(pak.data,"<u4",2*count,pak.pointer(skin+16)).reshape(-1,2)[drawn]
    weight_base=pak.pointer(skin+24)
    selected["weights"]=[pak.data[weight_base+int(off):weight_base+int(off)+4*int(n)] for n,off in influences]
    selected["triangles"]=indices.reshape(-1,3)
    return selected


def boundary(surface):
    edges = {}
    positions = [tuple(p) for p in surface[0].round(5)]
    for a,b,c in surface["triangles"]:
        for i,j in ((a,b),(b,c),(c,a)):
            if positions[i] == positions[j]:
                continue
            if positions[i] > positions[j]:
                i,j=j,i
            key=positions[i],positions[j]
            edges[key]=None if key in edges else (i,j)
    return {key:value for key,value in edges.items() if value is not None}


def surface_response(surface, indices, weights, maps):
    def interpolate(values):
        return np.einsum("ij,ijk->ik",weights,values[indices])
    uv=interpolate(surface[1].astype(float))
    responses=[]
    for path in maps[:2]:
        with Image.open(path) as im:
            responses.append(sample(np.asarray(im.convert("RGB")),uv))
    with Image.open(maps[2]) as im:
        slope=sample(np.asarray(im.convert("RGB")),uv)[:,maps[3]]/127.5-1
    n=unit(interpolate(surface[2][:,:3].astype(float)))
    tangent=interpolate(surface[3].astype(float))
    t=unit(tangent[:,:3]-n*(n*tangent[:,:3]).sum(1,keepdims=True))
    b=unit(np.cross(n,t))*(-np.sign(tangent[:,3,None]))
    z=np.sqrt(np.maximum(0,1-(slope*slope).sum(1,keepdims=True)))
    return (*responses,unit(n*z+t*slope[:,:1]+b*slope[:,1:]),interpolate(surface[11].astype(float)))


def check_join(first, second, first_maps, second_maps):
    a,b=boundary(first),boundary(second)
    keys=sorted(a.keys() & b.keys())
    if len(keys)<25:
        raise ValueError("Cannot locate a complete shared neck boundary")
    ai,bi,weights,side=[],[],[],[]
    for key in keys:
        for i,j in zip(a[key],b[key]):
            if first["weights"][i]!=second["weights"][j]:
                raise ValueError("Adjacent neck vertices use different joint weights")
        p,q=np.asarray(key)
        steps=max(2,int(np.ceil(np.linalg.norm(p-q)/.001)))
        for t in np.arange(steps)/steps:
            ai.append(a[key])
            bi.append(b[key])
            weights.append((1-t,t))
            side.append((1-t)*p[0]+t*q[0])
    weights=np.asarray(weights)
    x,y=[surface_response(s,np.asarray(ids),weights,maps) for s,ids,maps in
         ((first,ai,first_maps),(second,bi,second_maps))]
    angle=np.degrees(np.arccos(np.clip((x[2]*y[2]).sum(1),-1,1)))
    pigment=np.maximum(np.abs(x[0]-y[0]).max(1),np.abs(x[1]-y[1]).max(1))
    result={"edges":len(keys),"samples":len(weights),"weather_uv_max":float(np.abs(x[3]-y[3]).max())}
    for name,mask in (("left",np.array(side)<0),("right",np.array(side)>=0)):
        if not mask.any():
            raise ValueError("Missing side of collar")
        result[name]={"normal_p95_deg":round(float(np.percentile(angle[mask],95)),2),
                      "color_p95_255":round(float(np.percentile(pigment[mask],95)),2)}
    return result


def check(native,textures,authored,bake):
    slots=json.loads(authored.read_text())
    h=Pak(native/"chloe-head.pak")
    fitted=Pak(native/"chloe.pak")
    head=part(h,"Native_Head")
    neck=part(fitted,"Fitted_Collar")
    body=part(fitted,"Body")
    face=h.find_material("head")["textures"]
    clean,worn=COLOR,"g_tNdFetchBaseColor02Map"
    face_maps=[textures/(face[key]["hash"]+".png") for key in (clean,worn,"g_tNdFetchNormal01Map")]+[slice(0,2)]
    def mapped(name):
        profile=slots[name]
        return [profile["slots"][key]["file"] for key in (clean,worn)]+[profile["exposed_skin_pack"]["file"],slice(1,3)]
    joins={"face_to_collar":check_join(head,neck,face_maps,mapped("Fitted Collar")),
           "collar_to_body":check_join(neck,body,mapped("Fitted Collar"),mapped("Body"))}
    # Verify the finished compressed maps against fully covered direct donor
    # texels at the actual elbow vertices, independently of the authoring blend.
    arms=part(fitted,"Arms")
    x,y,_=arms[0].T
    at=arms[1][(np.abs(x)>.29)&(np.abs(x)<.38)&(y>1.1)&(y<1.25)].astype(float)
    with np.load(bake) as donor:
        uv=at[sample(donor["weight"][:,:,None],at)[:,0]>254]
        if len(uv)<50:raise ValueError("Insufficient elbow correspondence")
        with Image.open(slots["Arms"]["exposed_skin_pack"]["file"]) as im:
            stored=sample(np.asarray(im.convert("RGB")),uv)[:,1:3]
        raw=sample(donor["packed"],uv)[:,1:3]
        def decode(values):
            xy=values/127.5-1
            return unit(np.column_stack((xy,np.sqrt(np.maximum(0,1-(xy**2).sum(1))))))
        diff=np.degrees(np.arccos(np.clip((decode(stored)*decode(raw)).sum(1),-1,1)))
        with Image.open(slots["Arms"]["slots"][COLOR]["file"]) as im:
            err=np.abs(sample(np.asarray(im.convert("RGB")),uv)-sample(donor["clean"],uv)).max(1)
    return {"joins":joins,"elbow_vertex_samples":len(uv),
            "elbow_normal_p95_deg":round(float(np.percentile(diff,95)),2),
            "elbow_color_p95_255":round(float(np.percentile(err,95)),2)}


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("native","textures","authored","arm_bake","report"):parser.add_argument(key,type=Path)
    args=parser.parse_args()
    report=check(args.native,args.textures,args.authored,args.arm_bake)
    args.report.write_text(json.dumps(report,indent=2)+"\n")
    print(report)
    for name,join in report["joins"].items():
        if join["weather_uv_max"]>.001 or any(
                join[side]["normal_p95_deg"]>6 or join[side]["color_p95_255"]>6 for side in ("left","right")):
            raise SystemExit("Inspect the packed material along "+name)
    if report["elbow_normal_p95_deg"]>8 or report["elbow_color_p95_255"]>5:
        raise SystemExit("Inspect the retail elbow transfer before installation")
