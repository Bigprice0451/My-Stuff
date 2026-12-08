"""Measure the rendered texture inputs across the native face / collar edge."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image
from author_skin import sample, COLOR, PACK
from native_collar import body_join
from pak_material import Pak


def check(surface, face_material, textures, authored, body_name):
    native=json.loads(face_material.read_text())["textures"]
    collar=json.loads(authored.read_text())[body_name]["slots"]
    result={}
    for slot in (COLOR,"g_tNdFetchBaseColor02Map",PACK,"g_tNdFetchCWetnessMask04Map","g_tNdFetchMudMask04Map","g_tNdFetchDirtMask04Map","g_tNdFetchspecularMask04Map","g_tNdFetchSubsurfaceBlendMask01Map","g_tNdFetchVolumeTranslucency04Map"):
        data=[]
        for label,path in (("Native Head",textures/(native[slot]["hash"]+".png")),
                           ("Skin Transition",Path(collar[slot]["file"]))):
            keep=surface["surfaces"]==list(surface["materials"]).index(label)
            pos=surface["positions"][surface["indices"][keep].ravel()].round(5)
            uv=surface["uv"][keep].reshape(-1,2).copy()
            uv[:,1]=1-uv[:,1]
            with Image.open(path) as image:values=sample(np.array(image.convert("RGB")),uv)
            groups={}
            for point,value in zip(pos,values):
                groups.setdefault(tuple(point),[]).append(value if slot in (COLOR,"g_tNdFetchBaseColor02Map") else value[:1])
            data.append(groups)
        keys=data[0].keys()&data[1].keys()
        if len(keys)<30:raise ValueError("Cannot establish the retail face seam")
        error=np.array([np.max(np.abs(np.array(data[0][k])[:,None]-data[1][k]),axis=(0,1)) for k in keys])
        result[slot]={"vertices":len(keys),"median_absolute_error_255":np.median(error,axis=0).round(2).tolist(),
                      "worst_absolute_error_255":error.max(0).round(2).tolist()}
    return result


def check_shoulders(stream_folder, physical, authored):
    """Check the bare outer deltoids against occlusion baked on the fitted body."""
    geo=json.loads((stream_folder/"streams.json").read_text())
    before,after=[json.loads(p.read_text()) for p in (physical,authored)]
    report={}
    for name in ("Body","Arms"):
        with np.load(stream_folder/geo[name]["file"]) as mesh:
            tri=mesh["indices"].view("<u2").reshape(-1,3)
            pos=mesh["position"].view("<f4").reshape(-1,3)[tri].mean(1)
            uv=mesh["uv"].view("<f2").reshape(-1,2)[tri].astype(float).mean(1)
        mask=(np.abs(pos[:,0])>.15)&(np.abs(pos[:,0])<.24)&(pos[:,1]>1.33)&(pos[:,2]>0)
        if mask.sum()<20:
            raise ValueError("Insufficient outer shoulder coverage for "+name)
        channels=[]
        for profile in (before,after):
            with Image.open(profile[name]["slots"][PACK]["file"]) as im:
                channels.append(sample(np.asarray(im.convert("RGB")),uv[mask])[:,0])
        delta=np.abs(channels[0]-channels[1])
        report[name]={"triangles":int(mask.sum()),"ao_p95_change_255":round(float(np.percentile(delta,95)),2),
                      "ao_max_change_255":round(float(delta.max()),2)}
        # Small differences can come from block compression and the edge fade.
        # The original clothing shadows changed dozens of levels per triangle.
        if np.percentile(delta,95)>6 or delta.max()>14:
            raise ValueError("Clothing contact reaches the outer shoulder: "+str(report[name]))
        slots=after[name]["slots"]
        if slots["g_tNdFetchDirtMask04Map"]["sha256"]==slots["g_tNdFetchMudMask04Map"]["sha256"]:
            raise ValueError("Dry residue uses the same coverage map as wet mud")
    return report


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("source_surface","face_material","textures","authored","report"):
        parser.add_argument(name,type=Path)
    parser.add_argument("--head",type=Path)
    parser.add_argument("--streams",type=Path)
    parser.add_argument("--physical",type=Path,help="Pre-transfer skin-inputs.json for the shoulder comparison")
    args=parser.parse_args()
    if args.physical and not args.streams:
        parser.error("--physical requires --streams")
    if bool(args.head)!=bool(args.streams):
        parser.error("--head and --streams must be supplied together")
    surface=body_join(Pak(args.head),json.loads((args.streams/"streams.json").read_text()),args.streams) if args.head else np.load(args.source_surface)
    result=check(surface,args.face_material,args.textures,args.authored,"Body" if args.head else "Skin Transition")
    if args.physical:
        result["outer_shoulders"]=check_shoulders(args.streams,args.physical,args.authored)
    args.report.write_text(json.dumps(result,indent=2)+"\n")
    print(json.dumps(result))
