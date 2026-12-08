"""Compile DAZ surface colors, game-space normals and short-range occlusion."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import subprocess
from urllib.parse import unquote

import cv2
import numpy as np
from PIL import Image
from bake_skin import raster
from graft_layers import composite


def resolve(ref, roots):
    relative = unquote(ref).lstrip("/")
    for root in roots:
        path = root / relative
        if path.is_file():
            return path
    raise FileNotFoundError(relative)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("scene","streams","masks","texconv","output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--library", type=Path, action="append", required=True)
    parser.add_argument("--uhs-detail",required=True,type=Path,help="UHS assets/characters/skin_detail directory")
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(exist_ok=True, parents=True)
    masks = json.loads((args.masks/"body-mask-bindings.json").read_text())["surfaces"]
    raw = args.scene.read_bytes()
    scene = json.loads(gzip.decompress(raw) if raw.startswith(b"\x1f\x8b") else raw)
    mats = {}
    for mat in scene["scene"]["materials"]:
        group = mat["groups"][0]
        geo = mat["geometry"].lstrip("#")
        if group in masks and (geo in ("Genesis9-1","GoldenPalace_G9") or geo.startswith("KOTLChloeLLOriginalHead")):
            mats[group] = mat
    if set(mats) != set(masks):
        raise ValueError("One or more saved skin assignments are missing")
    manifest = {}
    # Texture names include their source identity. Identical maps on the graft
    # and torso are compressed once and get a single resource in the game.
    def encode(name, image, fmt):
        png = out/(name+".png")
        dest = out/(name+".dds")
        image.save(png)
        subprocess.run([str(args.texconv), "-nologo", "-f", fmt, "-m", "0",
                        "-y","-o", str(out), str(png)], check=True, stdout=subprocess.DEVNULL)
        png.unlink()
        return dest
    compiled = {}
    def mapped(source, kind):
        key = (source, kind)
        if key not in compiled:
            if source:
                with Image.open(source) as img:
                    image = img.convert("RGB")
                    image.thumbnail((2048,2048),Image.Resampling.LANCZOS)
                suffix = hashlib.sha256(source.read_bytes()).hexdigest()[:12]
            else:
                image = Image.new("RGB",(4,4),(128,128,255))
                suffix = "flat"
            if kind == "normal":
                r,g,b = image.split()
                image = Image.merge("RGB",(r,g.point(lambda x:255-x),b))
            compiled[key] = encode(kind+"-"+suffix, image, "BC5_UNORM" if kind=="normal" else "BC1_UNORM")
        return compiled[key]
    def entry(path):
        return {"file":str(path.resolve()), "sha256":hashlib.sha256(path.read_bytes()).hexdigest()}
    surface = np.load(args.streams/"lighting-surface.npz")
    ao = np.load(args.streams/"vertex-occlusion.npy")
    if len(ao) != len(surface["positions"]):
        raise ValueError("Occlusion and UV data come from different meshes")
    neutral_normal = mapped(None, "normal")
    zero_mask = encode("inactive-markings", Image.new("L",(4,4),0), "BC4_UNORM")
    for name, mat in mats.items():
        color = resolve(mat["diffuse"]["channel"]["image_file"], args.library)
        normal_ref = next((c["channel"]["image_file"]
                       for e in mat.get("extra",[]) for c in e.get("channels",[])
                       if c["channel"]["id"]=="Normal Map" and c["channel"].get("image_file")),None)
        # The nail tile has its own atlas. The scene's arm normal on the
        # fingernails uses a different UV tile.
        normal = resolve(normal_ref,args.library) if normal_ref and name != "Fingernails" else None
        idx = np.flatnonzero(surface["surfaces"]==list(surface["materials"]).index(name))
        source_color,source_normal=color,normal
        layers=[]
        if name.startswith("GP_"):
            color,normal,layers=composite(name,scene,surface,idx,color,normal,
                                          lambda ref:resolve(ref,args.library),out,args.uhs_detail)
        col, nrm = mapped(color,"color"), mapped(normal,"normal")
        xyz = np.repeat(ao[:,None], 3, axis=1)
        values, coverage = raster(xyz, surface["indices"][idx], surface["uv"][idx],1024)
        # Subpixel graft regions can have constant occlusion at all corners.
        # Their geometric area is still nonzero in the mesh.
        if not coverage.any():
            covered, coverage = raster(surface["positions"], surface["indices"][idx], surface["uv"][idx],1024)
            if not coverage.any():
                raise ValueError("Empty occlusion atlas for "+name)
            values[coverage!=0] = ao[surface["indices"][idx]].mean()
        _, labels = cv2.distanceTransformWithLabels(1-coverage, cv2.DIST_L2,5,labelType=cv2.DIST_LABEL_PIXEL)
        lut = np.zeros(int(labels.max())+1, np.uint8)
        lut[labels[coverage!=0]] = np.uint8(np.clip(values[:,:,0][coverage!=0]*255,0,255))
        with Image.open(normal) if normal else Image.new("RGB",(4,4),(128,128,255)) as image:
            nr = image.convert("RGB").resize((1024,1024), Image.Resampling.LANCZOS)
        x,y,_ = nr.split()
        packed = Image.merge("RGB",(Image.fromarray(lut[labels]),x,y.point(lambda v:255-v)))
        packed_file = encode(name.replace(" ","_")+"-packed",packed,"BC7_UNORM")
        files = {"g_tNdFetchBaseColor01Map": col, "g_tNdFetchBaseColor02Map": col,
                 "g_tNdFetchWrinkleBaseNormalMap": nrm, "g_tNdFetchNormal01Map": nrm,
                 "g_tNdFetchPack_AO_ANR_01Map": packed_file, "g_tNdFetchNormal02Map":neutral_normal,
                 "g_tNdFetchDetailNormal04Map": neutral_normal,
                 "g_tNdFetchBruiseBlend02Map":zero_mask, "g_tNdFetchLinearBlend03Map":zero_mask}
        slots = {slot:entry(path) for slot,path in files.items()}
        for slot,desc in masks[name]["maps"].items():
            original = entry(args.masks/desc["dds"])
            if original["sha256"] != desc["dds_sha256"]:
                raise ValueError("Authored mask changed for "+name)
            slots[slot] = original
        manifest[name] = {"base_color_source":str(source_color), "normal_source":str(source_normal) if source_normal else None,
                          "geoshells":layers,"graft_color":color.name if layers else None,"slots":slots}
    (out/"skin-inputs.json").write_text(json.dumps(manifest,indent=2)+"\n")
    print("Compiled native inputs for",len(manifest),"surfaces")


if __name__ == "__main__":
    main()
