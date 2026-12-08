"""Bake body-space weather and lighting masks into the actual DAZ surface UVs.

The collar samples Chloe's original face masks. Interior body response is
authored in metres, so UV seams use the same field on both sides. Masks are
linear data; the native game shader supplies the changing effect strengths.
"""
import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np
from PIL import Image
from scipy.spatial import cKDTree

SLOTS = {
    "wetness": "g_tNdFetchCWetnessMask04Map",
    "mud": "g_tNdFetchMudMask04Map",
    "dirt": "g_tNdFetchDirtMask04Map",
    "scatter": "g_tNdFetchSubsurfaceBlendMask01Map",
    "thickness": "g_tNdFetchVolumeTranslucency04Map",
    "specular": "g_tNdFetchspecularMask04Map",
}
SURFACES = {"Body", "Arms", "Legs", "G9 Head", "Skin Transition", "Fingernails", "Toenails"}

def smooth(low, high, x):
    t = np.clip((x-low)/(high-low), 0, 1)
    return t*t*(3-2*t)

def noise(xyz, scale):
    # Continuous trilinear value noise in rest-space metres. All surfaces
    # share the same lattice, including overlapping graft materials.
    p = xyz*scale
    cell = np.floor(p)
    phase = smooth(0,1,p-cell)
    total = np.zeros(len(p))
    for dx in range(2):
        for dy in range(2):
            for dz in range(2):
                offset = np.array([dx,dy,dz])
                seed = np.sin((cell+offset) @ np.array([12.9898,78.233,39.425]))*43758.5453
                total += (seed-np.floor(seed))*np.prod(np.where(offset,phase,1-phase),axis=1)
    return total

def reference_collar(data, material, texture_dir):
    keep = data["surfaces"] == list(data["materials"]).index("Native Head")
    points = data["positions"][data["indices"][keep]]
    uv = data["uv"][keep]
    # Sample vertices, edge midpoints and centroids. Duplicate seam vertices
    # average both original UV islands using the same spatial neighborhood.
    barycentric = np.array([[1,0,0],[0,1,0],[0,0,1],[.5,.5,0],[.5,0,.5],[0,.5,.5],[1/3]*3])
    pos = np.einsum("ki,tij->tkj",barycentric,points).reshape(-1,3)
    tex = np.einsum("ki,tij->tkj",barycentric,uv).reshape(-1,2)
    keep = pos[:,2] < pos[:,2].min()+.055
    pos,tex=pos[keep],tex[keep]
    channels=[]
    for slot in SLOTS.values():
        source=texture_dir/(material["textures"][slot]["hash"]+".png")
        with Image.open(source) as im:
            pixels=np.asarray(im.convert("L"))
        height,width=pixels.shape
        px=np.clip(np.rint(tex[:,0]*(width-1)).astype(int),0,width-1)
        py=np.clip(np.rint((1-tex[:,1])*(height-1)).astype(int),0,height-1)
        channels.append(pixels[py,px]/255.)
    return cKDTree(pos),np.column_stack(channels)

def match_face_edge(padded, data, material_path, texture_dir, sources=None):
    # The two material islands meet at the same physical edges. Follow the
    # original UV on each edge, including places where its sweat mask changes
    # abruptly. A spatial average of nearby face vertices loses this detail.
    positions = data["positions"].round(5)
    names = data["materials"].tolist()
    def edges(name):
        result = {}
        keep = data["surfaces"] == names.index(name)
        for ids,tex in zip(data["indices"][keep],data["uv"][keep]):
            for i,j in ((0,1),(1,2),(2,0)):
                a,b = tuple(positions[ids[i]]),tuple(positions[ids[j]])
                if a==b: continue
                if b<a: a,b,i0,i1=b,a,j,i
                else: i0,i1=i,j
                key=(a,b)
                # A closed triangle edge is interior to this material.
                result[key] = None if key in result else tex[[i0,i1]]
        return {k:v for k,v in result.items() if v is not None}
    face,collar=edges("Native Head"),edges("Skin Transition")
    anchors=[]; source_uv=[]; endpoints=[]; endpoint_uv=[]
    size=padded.shape[0]
    for key,tc in collar.items():
        if key not in face:continue
        count=max(2,int(np.ceil(np.linalg.norm(tc[1]-tc[0])*size*4))+1)
        t=np.linspace(0,1,count)[:,None]
        anchors.append((tc[0]*(1-t)+tc[1]*t)*[size,-size]+[-.5,size-.5])
        tf=face[key]
        source_uv.append(tf[0]*(1-t)+tf[1]*t)
        endpoints.extend(tc*[size,-size]+[-.5,size-.5]); endpoint_uv.extend(tf)
    # The transition mesh has UV fans. A corner on a shared geometric
    # vertex can occupy several islands even when only one of its edges
    # belongs to the face. Constrain all those corners to the same source.
    def corners(name):
        keep = data["surfaces"] == names.index(name)
        groups = {}
        for key,tc in zip(positions[data["indices"][keep]].reshape(-1,3),
                          data["uv"][keep].reshape(-1,2)):
            groups.setdefault(tuple(key),set()).add(tuple(tc))
        return groups
    face_uv,collar_uv=corners("Native Head"),corners("Skin Transition")
    for key in face_uv.keys() & collar_uv.keys():
        for tc in sorted(collar_uv[key]):
            pixel=np.asarray(tc)*[size,-size]+[-.5,size-.5]
            for tf in sorted(face_uv[key]):
                endpoints.append(pixel)
                endpoint_uv.append(tf)
    if not anchors:raise ValueError("No matched face-to-collar edges")
    anchors=np.concatenate(anchors)
    source_uv=np.concatenate(source_uv)
    # Include all pixels touched by bilinear sampling at the collar and fade
    # to the body-authored field in the next six pixels.
    tree=cKDTree(anchors)
    y0,x0=np.maximum(np.floor(anchors.min(0)[::-1]-9).astype(int),0)
    y1,x1=np.minimum(np.ceil(anchors.max(0)[::-1]+9).astype(int)+1,size)
    y,x=np.mgrid[y0:y1,x0:x1]
    distance,idx=tree.query(np.column_stack((x.ravel(),y.ravel())))
    use=distance<8
    xx,yy=x.ravel()[use],y.ravel()[use]
    tex=source_uv[idx[use]]
    mix=1-smooth(1.6,8,distance[use])
    if sources is None:
        sources=[(slot,"L") for slot in SLOTS.values()]
    for channel,(slot,band) in enumerate(sources):
        texpath=texture_dir/(material_path["textures"][slot]["hash"]+".png")
        with Image.open(texpath) as image:
            src=np.array(image.convert("L") if band=="L" else image.convert("RGB").getchannel(band))
        h,w=src.shape
        px=np.clip(tex[:,0]*w-.5,0,w-1)
        py=np.clip((1-tex[:,1])*h-.5,0,h-1)
        a,b=np.floor(px).astype(int),np.floor(py).astype(int)
        right,bottom=np.minimum(a+1,w-1),np.minimum(b+1,h-1)
        fx,fy=px-a,py-b
        val=(1-fx)*(1-fy)*src[b,a]+fx*(1-fy)*src[b,right]+(1-fx)*fy*src[bottom,a]+fx*fy*src[bottom,right]
        plane=padded[:,:,channel].astype(np.float32)
        plane[yy,xx]=plane[yy,xx]*(1-mix)+val*mix
        # Preserve the face value at shared vertices under bilinear filtering.
        # At sharp boundaries the UV layouts can have different texel density.
        # Matching only nearest samples along the seam can leave a bright dot.
        ep=np.clip(np.asarray(endpoints),0,size-1)
        euv=np.asarray(endpoint_uv)
        ex=np.clip(euv[:,0]*w-.5,0,w-1); ey=np.clip((1-euv[:,1])*h-.5,0,h-1)
        left,top=ex.astype(int),ey.astype(int)
        dx,dy=ex-left,ey-top
        right,bottom=np.minimum(left+1,w-1),np.minimum(top+1,h-1)
        wanted=(1-dx)*(1-dy)*src[top,left]+dx*(1-dy)*src[top,right]+(1-dx)*dy*src[bottom,left]+dx*dy*src[bottom,right]
        for _ in range(6):
            for (cx,cy),target in zip(ep,wanted):
                ix,iy=int(cx),int(cy)
                if ix+1>=size or iy+1>=size: continue
                wx,wy=cx-ix,cy-iy
                taps=np.array([[(1-wx)*(1-wy),wx*(1-wy)],[(1-wx)*wy,wx*wy]])
                block=plane[iy:iy+2,ix:ix+2]
                delta=target-np.sum(taps*block)
                block[:]=np.clip(block+taps*(delta/np.sum(taps*taps)),0,255)
        padded[:,:,channel]=np.rint(plane).astype(np.uint8)

def author(xyz, reference):
    x,y,z=xyz.T
    side=np.abs(x)
    coarse=noise(xyz,13)
    detail=noise(xyz,69)
    pattern=.7*coarse+.3*detail
    # More moisture on the chest, spine and inner arms. A broader mud mask
    # covers the shins, knees and forearms, with variation on exposed skin.
    trunk=np.exp(-((z-1.16)/.27)**2-(side/.24)**2)
    limb=smooth(.16,.40,side)
    lower=1-smooth(.48,1.06,z)
    upper=.25+.47*trunk+.12*limb+.22*pattern
    # A roll leaves broad contact patches with streaks along the direction of
    # travel. Warp that direction slowly across the skin to avoid regular bands.
    bend=noise(xyz+[.23,-.51,.37],5)-.5
    smear=np.column_stack((x+.38*z+.055*bend, y-.20*x, z-.36*x+.038*bend))
    contact=noise(smear+[.53,.21,-.34],[8,9,3])
    streak=noise(smear+[-.31,.73,.22],[30,22,9])
    deposit=smooth(.21,.81,.60*contact+.26*streak+.14*detail)
    mud=.025+.23*lower+.15*limb+.56*deposit
    # Fine dry residue spreads around deposits and into the thinner gaps.
    residue=noise(xyz+[.81,-.37,.46],21)
    dirt=.065+.17*lower+.11*limb+.28*deposit+.24*residue
    skin=.80+.12*pattern
    thin=.025+.19*limb+.07*(1-smooth(.03,.16,z))
    spec=.12+.09*trunk+.13*pattern
    values=np.column_stack((upper,mud,dirt,skin,thin,spec))
    near=z>1.285
    if np.any(near):
        tree,samples=reference
        dist,idx=tree.query(xyz[near],k=12)
        weights=1/np.maximum(dist,.0001)**2
        color=(samples[idx]*weights[:,:,None]).sum(1)/weights.sum(1)[:,None]
        mix=(1-smooth(.002,.069,dist[:,0]))[:,None]
        values[near]=values[near]*(1-mix)+color*mix
    return np.uint8(np.rint(255*np.clip(values,0,1)))

def raster(positions, triangles, tex, size):
    # The DAZ tiles carry integer U offsets. Do not wrap individual
    # vertices across a triangle at the border of a tile.
    tile=np.floor(tex.min(axis=(0,1)))
    tex=(tex-tile)*[size,-size]+[-.5,size-.5]
    grid=np.zeros((size,size,3),np.float32)
    coverage=np.zeros((size,size),np.uint8)
    for indices,uv in zip(triangles,tex):
        low=np.maximum(np.ceil(uv.min(0)).astype(int),0)
        high=np.minimum(np.floor(uv.max(0)).astype(int),size-1)
        if np.any(high<low): continue
        a,b,c=uv
        v=b-a
        w=c-a
        det=v[0]*w[1]-v[1]*w[0]
        if abs(det)<1e-9: continue
        xx,yy=np.meshgrid(np.arange(low[0],high[0]+1),np.arange(low[1],high[1]+1))
        dx=xx-a[0]; dy=yy-a[1]
        s=(dx*w[1]-dy*w[0])/det
        t=(v[0]*dy-v[1]*dx)/det
        inside=(s>=-1e-6)&(t>=-1e-6)&(s+t<=1.000001)
        if not np.any(inside): continue
        pts=positions[indices]
        grid[yy[inside],xx[inside]]=pts[0]+s[inside,None]*(pts[1]-pts[0])+t[inside,None]*(pts[2]-pts[0])
        coverage[yy[inside],xx[inside]]=1
    if not coverage.any():
        # Some graft surfaces occupy less than one texel across. Integrate
        # triangle centroids by true surface area in each touched texel.
        points=positions[triangles]
        area=np.linalg.norm(np.cross(points[:,1]-points[:,0],points[:,2]-points[:,0]),axis=1)
        centers=points.mean(1)
        pixels=np.clip(np.rint(tex.mean(1)).astype(int),0,size-1)
        for px,py in np.unique(pixels,axis=0):
            take=(pixels[:,0]==px)&(pixels[:,1]==py)&(area>0)
            if take.any():
                grid[py,px]=np.average(centers[take],axis=0,weights=area[take])
                coverage[py,px]=1
    return grid,coverage

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for arg in ("surface","face_material","texture_dir","output"):
        parser.add_argument(arg,type=Path)
    parser.add_argument("--size",type=int,default=1024,choices=(512,1024,2048))
    parser.add_argument("--game-surface",type=Path,
                        help="Rebake the GP masks into the exported detail-shell UVs")
    args=parser.parse_args()
    args.output.mkdir(parents=True,exist_ok=True)
    material=json.loads(args.face_material.read_text())
    with np.load(args.surface) as data:
        reference=reference_collar(data,material,args.texture_dir)
        game=None
        result={}
        if args.game_surface:
            game=np.load(args.game_surface)
            if not all(np.array_equal(game[k],data[k]) for k in ("materials","surfaces","indices")):
                raise ValueError("Game rig export does not match the original welded surface topology")
            existing=json.loads((args.output/"body-mask-bindings.json").read_text())
            if existing["resolution"]!=args.size:raise ValueError("Mask resolution changed")
            result=existing["surfaces"]
        for i,surface in enumerate(data["materials"].tolist()):
            if surface not in SURFACES and not surface.startswith("GP_"): continue
            if game is not None and not surface.startswith("GP_"):continue
            keep=data["surfaces"]==i
            if not np.any(keep):continue
            coords,mask=raster(data["positions"],data["indices"][keep],(game if game is not None else data)["uv"][keep],args.size)
            indices=np.flatnonzero(mask)
            if not len(indices):raise ValueError("No covered texels: "+surface)
            _,labels=cv2.distanceTransformWithLabels(1-mask,cv2.DIST_L2,5,labelType=cv2.DIST_LABEL_PIXEL)
            lookup=np.empty((len(indices)+1,len(SLOTS)),np.uint8)
            samples=coords.reshape(-1,3)[indices].astype(np.float64)
            for start in range(0,len(indices),65536):
                ids=indices[start:start+65536]
                lookup[labels.ravel()[ids]]=author(samples[start:start+65536],reference)
            padded=lookup[labels]
            if surface=="Skin Transition":
                match_face_edge(padded,data,material,args.texture_dir)
            maps={}
            for n,(name,slot) in enumerate(SLOTS.items()):
                filename=surface.replace(" ","_")+"-"+name+".png"
                path=args.output/filename
                Image.fromarray(padded[:,:,n]).save(path)
                maps[slot]={"file":filename,"sha256":hashlib.sha256(path.read_bytes()).hexdigest()}
            result[surface]={"triangles":int(keep.sum()),"covered_texels":len(indices),"maps":maps}
            print(surface,len(indices),flush=True)
    (args.output/"body-mask-bindings.json").write_text(json.dumps({"shader":material["shader"],
          "resolution":args.size,"color_space":"linear","surfaces":result},indent=2)+"\n")

if __name__=="__main__":
    main()
