"""Adapt finished face-layout textures to the retail exposed-skin shader.

Use the original face UVs on the fitted rings. This permutation stores its
shading normal beside AO, whereas the face keeps a separate base normal and
uses the green/blue AO texture channels for an ambient lighting normal.
"""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import sparse
from scipy.sparse.linalg import lsqr
from scipy.ndimage import distance_transform_edt

from author_skin import encode, sample, unit
from build_appearance import ARM_SLOTS, FITTED_COLLAR, game_tangents
from native_collar import joined_head
from pak_material import Pak

PACK = "g_tNdFetchPack_AO_ANR_01Map"
BASE_NORMAL = "g_tNdFetchNormal01Map"
NAIL_LIGHTING = "g_tNdFetchNailIBLThicknessMap"


def pack_normal(ao_path, normal_path, out, name, texconv):
    with Image.open(ao_path) as ao, Image.open(normal_path) as normal:
        ambient = ao.convert("RGB").getchannel("R")
        xy = normal.convert("RGB").resize(ambient.size, Image.Resampling.BILINEAR)
        packed = Image.merge("RGB", (ambient, xy.getchannel("R"), xy.getchannel("G")))
        return encode(out, name, np.asarray(packed), "BC7_UNORM", texconv)


def edge_geometry(mesh):
    pos = mesh["position"].view("<f4").reshape(-1,3)
    xyz = [tuple(point) for point in pos.round(5)]
    edges = {}
    for a,b,c in mesh["indices"].view("<u2").reshape(-1,3):
        for i,j in ((a,b),(b,c),(c,a)):
            if xyz[i] == xyz[j]:
                continue
            if xyz[i] > xyz[j]:
                i,j=j,i
            key=xyz[i],xyz[j]
            edges[key]=None if key in edges else (i,j)
    return {key:pair for key,pair in edges.items() if pair is not None}


def collar_frame(mesh, indices, weights):
    def interpolate(values):
        return np.einsum("ij,ijk->ik",weights,values[indices])
    uv=interpolate(mesh["uv"].view("<f2").reshape(-1,2).astype(float))
    normals=unit(interpolate(mesh["normal"].view("i1").reshape(-1,4)[:,:3]))
    tangent=interpolate(np.frombuffer(game_tangents(mesh),"i1").reshape(-1,4))
    u=unit(tangent[:,:3]-normals*(normals*tangent[:,:3]).sum(1,keepdims=True))
    v=unit(np.cross(normals,u))*(-np.sign(tangent[:,3,None]))
    return uv,normals,u,v


def fit_texels(pixels, uv, target):
    """Fit the bilinear texels along the weld and feather their correction."""
    h,w=pixels.shape[:2]
    pos=np.clip(uv*[w,h]-.5,0,[w-1.00001,h-1.00001])
    x,y=pos.astype(int).T
    fx,fy=(pos-np.floor(pos)).T
    ids=np.column_stack((y*w+x,y*w+x+1,(y+1)*w+x,(y+1)*w+x+1))
    used,cols=np.unique(ids,return_inverse=True)
    taps=np.column_stack(((1-fx)*(1-fy),fx*(1-fy),(1-fx)*fy,fx*fy))
    a=sparse.coo_matrix((taps.ravel(),(np.repeat(np.arange(len(pos)),4),cols.ravel())),
                        shape=(len(pos),len(used))).tocsr()
    error=target-sample(pixels,uv)
    delta=np.column_stack([lsqr(a,ch,damp=.20,atol=.0001,btol=.0001,iter_lim=80)[0] for ch in error.T])
    # Limit the distance transform to the collar's rectangle in the body UV atlas.
    yy,xx=np.divmod(used,w)
    x0,y0=max(0,xx.min()-7),max(0,yy.min()-7)
    view=pixels[y0:yy.max()+8,x0:xx.max()+8]
    outside=np.ones(view.shape[:2],bool)
    outside[yy-y0,xx-x0]=False
    distance,nearest=distance_transform_edt(outside,return_indices=True)
    correction=np.zeros(view.shape,float)
    correction[yy-y0,xx-x0]=delta
    fade=np.clip(1-distance/6,0,1)
    fade=fade*fade*(3-2*fade)
    view[:]=np.rint(np.clip(view+correction[tuple(nearest)]*fade[:,:,None],0,255))
    return pixels


def fit_collar(body, collar, streams, head, out, texconv):
    registry=json.loads((streams/"streams.json").read_text())
    rings=joined_head(Pak(head),registry,streams,"collar")
    with np.load(streams/registry["Body"]["file"]) as saved:
        torso={key:saved[key] for key in ("position","indices","uv","normal")}
    native, fitted=edge_geometry(rings),edge_geometry(torso)
    keys=sorted(native.keys() & fitted.keys())
    if len(keys)<30:
        raise ValueError("Missing fitted collar boundary")
    src,dst,blend=[],[],[]
    for key in keys:
        p,q=np.asarray(key)
        count=max(4,int(np.ceil(np.linalg.norm(p-q)/.00025)))
        for t in np.arange(count)/count:
            src.append(native[key])
            dst.append(fitted[key])
            blend.append((1-t,t))
    blend=np.asarray(blend)
    suv,sn,su,sv=collar_frame(rings,np.asarray(src),blend)
    duv,_,du,dv=collar_frame(torso,np.asarray(dst),blend)
    def read(entry):
        with Image.open(entry["file"]) as im:
            return np.array(im.convert("RGB"))
    for name in ("g_tNdFetchBaseColor01Map","g_tNdFetchBaseColor02Map"):
        original=read(body["slots"][name])
        target=sample(read(collar["slots"][name]),suv)
        body["slots"][name]=encode(out,"body-join-"+name,fit_texels(original,duv,target),"BC7_UNORM",texconv)
    packed=read(body["exposed_skin_pack"])
    values=sample(read(collar["exposed_skin_pack"]),suv)
    xy=values[:,1:]/127.5-1
    z=np.sqrt(np.maximum(0,1-(xy*xy).sum(1,keepdims=True)))
    shading=unit(sn*z+su*xy[:,:1]+sv*xy[:,1:])
    target=np.column_stack((values[:,0],127.5*(1+(shading*du).sum(1)),127.5*(1+(shading*dv).sum(1))))
    body["exposed_skin_pack"]=encode(out,"Body-exposed-weld",fit_texels(packed,duv,target),"BC7_UNORM",texconv)


def prepare(authored, head, textures, streams, texconv, out):
    out.mkdir(parents=True, exist_ok=True)
    profiles = json.loads(authored.read_text())
    for name in ("Body", "Arms"):
        slots = profiles[name]["slots"]
        profiles[name]["exposed_skin_pack"] = pack_normal(
            slots[PACK]["file"], slots[BASE_NORMAL]["file"], out, name + "-exposed-normal", texconv)

    native = Pak(head).find_material("head")["textures"]
    def source(slot):
        return textures / (native[slot]["hash"] + ".png")

    slots = {}
    compiled = {}
    neck_pack = pack_normal(source(PACK), source(BASE_NORMAL), out, "neck-exposed-normal", texconv)
    for key in ARM_SLOTS.values():
        if key == NAIL_LIGHTING:
            slots[key] = profiles["Body"]["slots"][key]
        elif key == PACK:
            slots[key] = neck_pack
        else:
            scalar = key not in ("g_tNdFetchBaseColor01Map", "g_tNdFetchBaseColor02Map",
                                 "g_tNdFetchNormal02Map", "g_tNdFetchLinearBlend03Map")
            fmt = "BC4_UNORM" if scalar else "BC5_UNORM" if key == "g_tNdFetchNormal02Map" else "BC7_UNORM"
            path = source(key)
            if (path,fmt) not in compiled:
                with Image.open(path) as im:
                    pixels = np.asarray(im.convert("L" if scalar else "RGBA"))
                compiled[path,fmt] = encode(out, "neck-" + path.stem + "-" + fmt, pixels, fmt, texconv)
            slots[key] = compiled[path,fmt]
    profiles[FITTED_COLLAR] = {"slots": slots, "exposed_skin_pack": neck_pack}
    fit_collar(profiles["Body"], profiles[FITTED_COLLAR], streams, head, out, texconv)
    manifest = out / "skin-inputs.json"
    stage = manifest.with_suffix(".building")
    stage.write_text(json.dumps(profiles, indent=2) + "\n")
    stage.replace(manifest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("authored", "retail_head", "textures", "streams", "texconv", "out"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    prepare(args.authored, args.retail_head, args.textures, args.streams, args.texconv, args.out.resolve())
