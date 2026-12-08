"""Read the packed head and body and measure skin continuity at their shared vertices."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image
from pak_material import Pak
from author_skin import COLOR, PACK, sample, unit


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
    drawn=np.unique(np.frombuffer(pak.data,"<u2",pak.unpack("<I",mesh+40)[0],pak.pointer(mesh+72)))
    return {key:value[drawn] for key,value in channels.items()}


def edge_samples(channels,path,keys,bands=slice(1,3)):
    groups={}
    for i,p in enumerate(channels[0].round(5)):
        key=tuple(p)
        if key in keys:groups.setdefault(key,[]).append(i)
    ids=np.array([i for k in sorted(keys) for i in groups[k]])
    with Image.open(path) as im:
        xy=sample(np.asarray(im.convert("RGB")),channels[1][ids].astype(float))[:,bands]/127.5-1
    n=unit(channels[2][ids,:3].astype(float))
    t=unit(channels[3][ids,:3].astype(float))
    b=unit(np.cross(n,t))*(-np.sign(channels[3][ids,3,None]))
    world=unit(n*np.sqrt(np.maximum(0,1-(xy**2).sum(1,keepdims=True)))+t*xy[:,:1]+b*xy[:,1:])
    cuts=np.cumsum([len(groups[k]) for k in sorted(keys)])[:-1]
    return np.split(world,cuts),np.split(channels[11][ids].astype(float),cuts)


def check(native,textures,authored,bake):
    slots=json.loads(authored.read_text())
    h=Pak(native/"chloe-head.pak")
    head=part(h,"Native_Head")
    head_map=textures/(h.find_material("head")["textures"][PACK]["hash"]+".png")
    body=part(Pak(native/"chloe.pak"),"Body")
    keys=set(map(tuple,head[0].round(5)))&set(map(tuple,body[0].round(5)))
    if len(keys)<30:raise ValueError("Cannot locate the fitted neck join")
    hn,hu=edge_samples(head,head_map,keys)
    bn,bu=edge_samples(body,Path(slots["Body"]["slots"][PACK]["file"]),keys)
    angle=[np.degrees(np.arccos(np.clip((h@b.T).min(),-1,1))) for h,b in zip(hn,bn)]
    atlas=max(float(np.abs(h[:,None]-b).max()) for h,b in zip(hu,bu))
    # Verify the finished compressed maps against fully covered direct donor
    # texels at the actual elbow vertices, independently of the authoring blend.
    arms=part(Pak(native/"chloe.pak"),"Arms")
    x,y,_=arms[0].T
    at=arms[1][(np.abs(x)>.29)&(np.abs(x)<.38)&(y>1.1)&(y<1.25)].astype(float)
    with np.load(bake) as donor:
        uv=at[sample(donor["weight"][:,:,None],at)[:,0]>254]
        if len(uv)<50:raise ValueError("Insufficient elbow correspondence")
        with Image.open(slots["Arms"]["slots"][PACK]["file"]) as im:
            stored=sample(np.asarray(im.convert("RGB")),uv)[:,1:3]
        raw=sample(donor["packed"],uv)[:,1:3]
        def decode(values):
            xy=values/127.5-1
            return unit(np.column_stack((xy,np.sqrt(np.maximum(0,1-(xy**2).sum(1))))))
        diff=np.degrees(np.arccos(np.clip((decode(stored)*decode(raw)).sum(1),-1,1)))
        with Image.open(slots["Arms"]["slots"][COLOR]["file"]) as im:
            err=np.abs(sample(np.asarray(im.convert("RGB")),uv)-sample(donor["clean"],uv)).max(1)
    result={"neck_vertices":len(keys),"normal_angle_median_deg":round(float(np.median(angle)),2),
            "normal_angle_p95_deg":round(float(np.percentile(angle,95)),2),
            "normal_angle_max_deg":round(float(np.max(angle)),2),"max_weather_uv_error":atlas,
            "elbow_vertex_samples":len(uv),"elbow_normal_p95_deg":round(float(np.percentile(diff,95)),2),"elbow_color_p95_255":round(float(np.percentile(err,95)),2)}
    # The face permutation uses separate base, wrinkle and detail normals.
    # A passing packed-normal check alone missed the visible collar in sunlight.
    result["lighting_layers"]={}
    for slot in ("g_tNdFetchNormal01Map","g_tNdFetchWrinkleBaseNormalMap","g_tNdFetchNormal02Map","g_tNdFetchDetailNormal04Map"):
        source=textures/(h.find_material("head")["textures"][slot]["hash"]+".png")
        donor,_=edge_samples(head,source,keys,slice(0,2))
        receiver,_=edge_samples(body,Path(slots["Body"]["slots"][slot]["file"]),keys,slice(0,2))
        error=[np.degrees(np.arccos(np.clip((a@b.T).min(),-1,1))) for a,b in zip(donor,receiver)]
        result["lighting_layers"][slot]={"median_deg":round(float(np.median(error)),2),
                                        "p95_deg":round(float(np.percentile(error,95)),2)}
    return result


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("native","textures","authored","arm_bake","report"):parser.add_argument(key,type=Path)
    args=parser.parse_args()
    report=check(args.native,args.textures,args.authored,args.arm_bake)
    args.report.write_text(json.dumps(report,indent=2)+"\n")
    print(report)
    if any(value["p95_deg"]>6 for value in report["lighting_layers"].values()):
        raise SystemExit("A face lighting layer breaks at the body join")
    if report["max_weather_uv_error"]>.001 or report["normal_angle_p95_deg"]>8 or report["elbow_normal_p95_deg"]>8 or report["elbow_color_p95_255"]>5:
        raise SystemExit("Inspect the neck or retail elbow transfer before installation")

