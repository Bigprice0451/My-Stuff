"""Bake retail Chloe's complexion and contact shading into the fitted skin."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

import cv2
import numpy as np
from PIL import Image
from scipy.spatial import cKDTree

from bake_skin import raster, smooth, match_face_edge
from pak_material import Pak
from retail_arms import RetailArms
from native_collar import body_join, CollarProjection, joined_head
from build_appearance import game_tangents

COLOR = "g_tNdFetchBaseColor01Map"
PACK = "g_tNdFetchPack_AO_ANR_01Map"


def unit(v):
    return v/np.maximum(np.linalg.norm(v,axis=-1,keepdims=True),1e-8)


def sample(image, uv):
    h, w = image.shape[:2]
    x, y = np.clip(uv * [w, h] - .5, [0, 0], [w-1, h-1]).T
    i, j = x.astype(int), y.astype(int)
    dx, dy = (x-i)[:,None], (y-j)[:,None]
    right, down = np.minimum(i+1,w-1), np.minimum(j+1,h-1)
    return ((1-dx)*(1-dy)*image[j,i] + dx*(1-dy)*image[j,right]
            + (1-dx)*dy*image[down,i] + dx*dy*image[down,right])


class RetailSkin:
    """Use retail pigmentation and pore relief from the same uncovered skin patch."""
    def __init__(self, originals, textures):
        face=Pak(originals/"chloe-head.pak")
        mesh=face.pointer(face.geometry()+40)+11*176
        count=face.unpack("<I",mesh+36)[0]
        desc=face.pointer(mesh+56)
        xyz=np.frombuffer(face.data,"<f4",3*count,face.pointer(desc+16)).reshape(-1,3)
        uv=np.frombuffer(face.data,"<f2",2*count,face.pointer(desc+40)).reshape(-1,2)
        cheek=(np.abs(xyz[:,0])>.035)&(np.abs(xyz[:,0])<.074)&(xyz[:,1]>1.558)&(xyz[:,1]<1.61)&(xyz[:,2]>.074)
        path=textures/(face.material(face.pointer(mesh+80))["textures"][COLOR]["hash"]+".png")
        with Image.open(path) as im:
            self.tone=np.median(sample(np.asarray(im.convert("RGB")),uv[cheek]),axis=0).astype("f4")
        donor=RetailArms(Pak(originals/"chloe.pak"))
        box=donor.skin_patch(textures)
        def crop(slot):
            img=Image.fromarray(donor.image(textures,slot)).resize((2048,2048),Image.Resampling.LANCZOS)
            return np.asarray(img.crop(box),dtype="f4")
        pigment=crop(COLOR)
        self.color=pigment-cv2.GaussianBlur(pigment,(0,0),12)
        self.wear=crop("g_tNdFetchBaseColor02Map")-pigment
        normal=crop("g_tNdFetchPack_AO_NR_01Map")[:,:,1:3]
        self.relief=normal-cv2.GaussianBlur(normal,(0,0),4)
        self.surface={}
        for slot in ("g_tNdFetchspecularMask04Map","g_tNdFetchSkinSweat04Map"):
            values=crop(slot)[:,:,0:1]
            self.surface[slot]=(values[:,:,0]-cv2.GaussianBlur(values[:,:,0],(0,0),5))[:,:,None]

    def tile(self, patch, shape, normal=False):
        # Reflect adjacent tiles and their tangent slopes together. All fields
        # use the same physical frequency at every output resolution.
        h,w=shape
        def coords(length,span):
            u=(np.arange(length)+.5)*2048/length
            q=u.astype(int)%(2*span)
            return np.minimum(q,2*span-1-q),np.where(q<span,1,-1)
        x,sx=coords(w,patch.shape[1]);y,sy=coords(h,patch.shape[0])
        pixels=patch[y[:,None],x]
        if normal:
            pixels[:,:,0]*=sx[None,:]
            pixels[:,:,1]*=sy[:,None]
        return pixels

    def weather_detail(self, key, world, size):
        # Give nearby texels a shared phase in the actor's rest pose. Mirrored
        # UV islands would otherwise repeat identical droplet clusters across
        # the chest. The native mask keeps control of overall sweat coverage.
        xyz=cv2.resize(world,size)
        x,y,z=xyz.transpose(2,0,1)
        u=(x+.56*z)*3900+22*np.sin(28*y+12*z)
        v=(y-.43*z)*3900+19*np.sin(31*x-18*z)
        patch=self.surface[key][:,:,0]
        return .30*cv2.remap(patch,u,v,cv2.INTER_LINEAR,borderMode=cv2.BORDER_REFLECT_101)


class CollarResponse:
    """Sample the real lower neck edge and fade its response onto adjacent skin."""
    slots=((COLOR,3),("g_tNdFetchBaseColor02Map",3),(PACK,1),("g_tNdFetchCWetnessMask04Map",1),
           ("g_tNdFetchMudMask04Map",1),("g_tNdFetchDirtMask04Map",1),("g_tNdFetchspecularMask04Map",1))

    def __init__(self, join, face, textures):
        points=join["positions"][join["indices"]].round(5)
        head,body=join["surfaces"]==0,join["surfaces"]==1
        corners=points[head].reshape(-1,3)
        boundary=set(map(tuple,corners)) & set(map(tuple,points[body].reshape(-1,3)))
        keep=np.array([tuple(v) in boundary for v in corners])
        centers,which=np.unique(corners[keep],axis=0,return_inverse=True)
        self.tree=cKDTree(centers)
        uv=join["uv"][head].reshape(-1,2)[keep].copy()
        uv[:,1]=1-uv[:,1]
        self.samples={}
        for slot,channels in self.slots:
            with Image.open(textures/(face["textures"][slot]["hash"]+".png")) as im:
                # This is a broad transition. The separate edge pass restores
                # the detailed native texture along the actual weld.
                pixels=np.asarray(im.convert("RGB").resize((128,128),Image.Resampling.BOX))
            values=sample(pixels,uv)[:,:channels]
            totals=np.zeros((len(centers),channels))
            np.add.at(totals,which,values)
            self.samples[slot]=totals/np.bincount(which)[:,None]

    def prepare_detail(self, pak, streams, folder, textures, face):
        # Use the tangent frame actually submitted by the joined head. At the
        # body's different UV orientation the same two stored normal channels
        # would bend light in a different direction.
        self.projection=CollarProjection(pak)
        src=joined_head(pak,streams,folder)
        xyz=src["position"].view("<f4").reshape(-1,3)
        use=self.tree.query(xyz)[0]<.00002
        self.frame_tree=cKDTree(xyz[use])
        self.edge_uv=src["uv"].view("<f2").reshape(-1,2)[use].astype(float)
        n=unit(src["normal"].view("i1").reshape(-1,4)[use,:3].astype(float))
        t=np.frombuffer(game_tangents(src),"i1").reshape(-1,4)[use]
        self.base_normal=n
        self.u=unit(t[:,:3].astype(float))
        self.v=unit(np.cross(n,self.u))*(-np.sign(t[:,3,None]))
        self.detail={}
        for slot,_ in self.slots:
            with Image.open(textures/(face["textures"][slot]["hash"]+".png")) as im:
                self.detail[slot]=np.array(im.convert("RGB"))

    def project_detail(self, world, fade, targets):
        # Reproject only the narrow strip beside the neck. Farther onto the
        # shoulders the retail UVs cover the shirt. The broad edge average
        # remains the transition into the fitted skin.
        take=fade>.44
        delta=np.zeros((*fade.shape,3),dtype="f4")
        if not take.any():
            return delta
        points,inv=np.unique(world[take],axis=0,return_inverse=True)
        tc=np.concatenate([self.projection.project(points[i:i+256]) for i in range(0,len(points),256)])
        influence=smooth(.44,.96,fade[take])[:,None]
        # Extending a detailed face texel past its last native triangle
        # stretches one fleck into a stripe. Keep high-frequency masks close
        # to the exact weld; the filtered retail values carry the wide blend.
        mask_influence=smooth(.91,.995,fade[take])[:,None]
        for slot,channels in self.slots:
            values=sample(self.detail[slot],tc)
            old=targets[slot][take]
            alpha=influence if channels==3 else mask_influence
            targets[slot][take]=old+alpha*(values[inv,:channels]-old)
        dist,idx=self.frame_tree.query(points,k=4)
        w=1/np.maximum(.0001,dist)**2
        w/=w.sum(1,keepdims=True)
        t=unit(np.einsum("ij,ijk->ik",w,self.u[idx]))
        b=unit(np.einsum("ij,ijk->ik",w,self.v[idx]))
        xy=sample(self.detail[PACK],tc)[:,1:3]/127.5-1
        delta[take]=(t*xy[:,0:1]+b*xy[:,1:2])[inv]*influence
        return delta

    def constrain_normals(self, packed, geometry, tangent, bitangent):
        # Bilinear samples at the shared UV endpoints must give the same light
        # direction after compression, even if each tile has a different UV fan.
        pos=geometry["position"].view("<f4").reshape(-1,3)
        uv=geometry["uv"].view("<f2").reshape(-1,2).astype(float)
        distances,idx=self.frame_tree.query(pos)
        ids=np.flatnonzero(distances<.00002)
        src=idx[ids]
        xy=sample(self.detail[PACK],self.edge_uv[src])[:,1:3]/127.5-1
        z=np.sqrt(np.maximum(0,1-(xy**2).sum(1,keepdims=True)))
        shade=unit(self.base_normal[src]*z+self.u[src]*xy[:,:1]+self.v[src]*xy[:,1:])
        local=np.column_stack(((shade*tangent[ids]).sum(1),(shade*bitangent[ids]).sum(1)))
        target=127.5*(1+np.clip(local,-1,1))
        size=np.array(packed.shape[1::-1])
        points=uv[ids]*size-.5
        delta=target-sample(packed[:,:,1:3],uv[ids])
        # Accumulate duplicate UV corners together, tapering corrections into
        # the existing normal field over four texels.
        accum=np.zeros((*packed.shape[:2],2),"f4")
        total=np.zeros(packed.shape[:2],"f4")
        for center,offset in zip(points,delta):
            lo=np.maximum(0,np.floor(center-5).astype(int))
            hi=np.minimum(size,np.ceil(center+5).astype(int)+1)
            ys,xs=np.mgrid[lo[1]:hi[1],lo[0]:hi[0]]
            w=1-smooth(1.55,5,np.hypot(xs-center[0],ys-center[1]))
            accum[ys,xs]+=w[:,:,None]*offset
            total[ys,xs]+=w
        adjust=accum/np.maximum(total,1)[:,:,None]
        packed[:,:,1:3]=np.uint8(np.clip(np.rint(packed[:,:,1:3]+adjust),0,255))

    def at(self, world):
        dist,indices=self.tree.query(world,k=8)
        weight=np.exp(-(dist**2-dist[:,:,:1]**2)/(.026**2))
        weight/=weight.sum(2,keepdims=True)
        fade=(1-smooth(.002,.074,dist[:,:,0])).astype("f4")
        targets={k:np.einsum("ijk,ijkl->ijl",weight,v[indices]).astype("f4") for k,v in self.samples.items()}
        return fade,targets


def encode(out, name, pixels, fmt, texconv):
    png=out/(name+".png")
    Image.fromarray(np.uint8(np.clip(np.rint(pixels),0,255))).save(png)
    subprocess.run([str(texconv),"-nologo","-f",fmt,"-m","0","-y","-o",str(out),str(png)],
                   check=True,stdout=subprocess.DEVNULL)
    dds=png.with_suffix(".dds")
    png.unlink()
    return {"file":str(dds.resolve()),"sha256":hashlib.sha256(dds.read_bytes()).hexdigest()}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ("originals","textures","streams","profiles","texconv","output"):
        p.add_argument(name,type=Path)
    p.add_argument("--source-surface",required=True,type=Path)
    p.add_argument("--uhs-detail",required=True,type=Path,help="UHS assets/characters/skin_detail directory")
    p.add_argument("--retail-arms",type=Path,help="Projected retail arm atlas from bake_retail_arms.py")
    a=p.parse_args()
    out=a.output.resolve()
    out.mkdir(parents=True,exist_ok=True)
    profiles=json.loads(a.profiles.read_text())
    streams=json.loads((a.streams/"streams.json").read_text())
    if a.retail_arms is None:
        from bake_retail_arms import bake
        a.retail_arms=out/"retail-arm-bake.npz"
        bake(a.originals/"chloe.pak",a.textures,a.streams/streams["Arms"]["file"],a.retail_arms)
    with np.load(a.retail_arms) as baked:
        arms={key:baked[key] for key in baked.files}
    ref=RetailSkin(a.originals,a.textures)
    face=Pak(a.originals/"chloe-head.pak").find_material("head")
    welded=np.load(a.source_surface)
    join=body_join(Pak(a.originals/"chloe-head.pak"),streams,a.streams)
    collar=CollarResponse(join,face,a.textures)
    collar.prepare_detail(Pak(a.originals/"chloe-head.pak"),streams,a.streams,a.textures,face)
    arm_material=Pak(a.originals/"chloe.pak").find_material("chloe-arms")
    arm_lighting="g_tNdFetchNailIBLThicknessMap"
    with Image.open(a.textures/(arm_material["textures"][arm_lighting]["hash"]+".png")) as im:
        # Median non-nail skin from the native packed texture preserves its IBL
        # and thickness channels, including the original zero alpha.
        atlas=np.asarray(im.convert("RGBA"))
        sample_pixels=atlas[(atlas[:,:,0]==0)&(atlas[:,:,3]==0)]
        neutral=np.median(sample_pixels,axis=0).round().astype("u1")
    skin_lighting=encode(out,"exposed-skin-ibl",np.tile(neutral,(4,4,1)),"BC7_UNORM",a.texconv)
    # The source collar already matches the converted G9 skin. Estimate a
    # common grade for every tile so their painted relative pigment survives.
    with Image.open(profiles["Body"]["base_color_source"]) as img:
        base=np.array(img.convert("RGB").resize((256,256))).astype(float)
    select=(base[:,:,0]>140)&(base[:,:,1]>85)&(base[:,:,1]<185)&(base[:,:,2]>50)&(base[:,:,2]<155)
    source_tone=np.median(base[select],axis=0)
    grade=ref.tone/source_tone
    print("Retail cheek RGB",ref.tone,"body source RGB",source_tone,flush=True)
    for name,profile in profiles.items():
        profile["slots"][arm_lighting]=skin_lighting
        if name in ("Fingernails","Toenails"):continue
        geometry=np.load(a.streams/streams[name]["file"])
        pos=geometry["position"].view("<f4").reshape(-1,3)
        uv=geometry["uv"].view("<f2").reshape(-1,2).astype(float)
        uv[:,1]=1-uv[:,1]
        faces=geometry["indices"].view("<u2").reshape(-1,3)
        world,coverage=raster(pos,faces,uv[faces],512)
        good=coverage!=0
        if not good.any():raise ValueError("Empty skin UVs on "+name)
        _,labels=cv2.distanceTransformWithLabels(1-coverage,cv2.DIST_L2,5,labelType=cv2.DIST_LABEL_PIXEL)
        lut=np.zeros(labels.max()+1,dtype=int)
        lut[labels[good]]=np.flatnonzero(good)
        world=world.reshape(-1,3)[lut[labels]]
        neck,edge=collar.at(world) if name in ("Body","Arms") else (None,None)
        perturb=collar.project_detail(world,neck,edge) if edge is not None else None
        slots=profile["slots"]
        col_file=(a.profiles.parent/profile["graft_color"] if profile.get("graft_color")
                  else Path(profile["base_color_source"]))
        with Image.open(col_file) as im:
            im=im.convert("RGB")
            im.thumbnail((2048,2048),Image.Resampling.LANCZOS)
            paint=np.array(im,dtype="f4")
        h,w=paint.shape[:2]
        def scale(v):
            return cv2.resize(v,(w,h),interpolation=cv2.INTER_LINEAR)
        # Preserve the fitted body's broad anatomy and localized pigmentation.
        # Covered retail regions have no bare-body photograph. Use the native
        # forearm's paired fine pigment and pore relief in those regions.
        fitted=paint*grade.astype("f4")
        native_skin=name in ("Body","Arms","Legs")
        pigment=np.float32(1)
        if native_skin:
            x,y,z=world.transpose(2,0,1)
            chest=smooth(.035,.06,np.abs(x))*(1-smooth(.13,.17,np.abs(x)))*smooth(.045,.095,z)
            chest*=smooth(1.04,1.11,y)*(1-smooth(1.23,1.30,y))
            pelvis=(1-smooth(.09,.15,np.abs(x)))*smooth(.72,.79,y)*(1-smooth(.94,1.015,y))
            pigment=scale(.44+.56*np.maximum(chest,pelvis))[:,:,None]
        clean=ref.tone+(fitted-ref.tone)*pigment
        if native_skin:
            clean+=ref.tile(ref.color,(h,w))
        damage=clean+ref.tile(ref.wear,(h,w)) if native_skin else clean.copy()
        def transfer_arm(values,key):
            size=values.shape[1],values.shape[0]
            height_mask=1-smooth(1.285,1.331,world[:,:,1])
            alpha=cv2.resize(arms["weight"],size,interpolation=cv2.INTER_AREA).astype("f4")/255
            alpha*=cv2.resize(height_mask,size)
            donor=cv2.resize(arms[key],size,interpolation=cv2.INTER_AREA)
            if values.ndim==3:alpha=alpha[:,:,None]
            return values+(donor.astype("f4")-values)*alpha
        if name=="Arms":
            clean=transfer_arm(clean,"clean")
            damage=transfer_arm(damage,"worn")
        if edge is not None:
            nearby=scale(neck)[:,:,None]
            clean+=(scale(edge[COLOR])-clean)*nearby
            damage+=(scale(edge["g_tNdFetchBaseColor02Map"])-damage)*nearby
        if name in ("Body","Skin Transition"):
            for pixels,slot in ((clean,COLOR),(damage,"g_tNdFetchBaseColor02Map")):
                match_face_edge(pixels,join if name=="Body" else welded,face,a.textures,[(slot,b) for b in "RGB"])
        stem=name.replace(" ","_")
        color_fmt="BC7_UNORM" if name in ("Arms","Body","Legs") else "BC1_UNORM"
        slots[COLOR]=encode(out,stem+"-complexion",clean,color_fmt,a.texconv)
        slots["g_tNdFetchBaseColor02Map"]=encode(out,stem+"-wear-color",damage,color_fmt,a.texconv)
        with Image.open(slots[PACK]["file"]) as im:packed=np.array(im.convert("RGB"))
        dims=(packed.shape[1],packed.shape[0])
        if native_skin:
            xy=packed[:,:,1:3].astype("f4")
            xy+=ref.tile(ref.relief,packed.shape[:2],normal=True)
            packed[:,:,1:3]=np.clip(np.rint(xy),0,255)
        if name=="Arms":
            packed=np.uint8(np.clip(np.rint(transfer_arm(packed.astype("f4"),"packed")),0,255))
        if edge is not None:
            fade=cv2.resize(neck,dims)
            packed[:,:,0]=np.rint(packed[:,:,0]*(1-fade)+cv2.resize(edge[PACK][:,:,0],dims)*fade)
        # Transfer the retail normal through world space. The neck and torso
        # UV islands have different tangent directions even at a welded edge.
        normal=unit(geometry["normal"].view("i1").reshape(-1,4)[:,:3].astype(float))
        tangent=np.frombuffer(game_tangents(geometry),"i1").reshape(-1,4)
        t=unit(tangent[:,:3].astype(float))
        b=unit(np.cross(normal,t))*(-np.sign(tangent[:,3,None]))
        for band,axis in ((1,t),(2,b)):
            frame,_=raster(axis,faces,uv[faces],512)
            frame=unit(frame.reshape(-1,3)[lut[labels]])
            if perturb is not None:
                # Fade the actual face perturbation in the body's own tangent
                # basis, independently of the position-only shoulder AO.
                component=np.sum(frame*perturb,axis=2)
                local=smooth(.44,.96,neck)
                strength=cv2.resize(local,dims)
                current=packed[:,:,band].astype("f4")-127.5
                packed[:,:,band]=np.clip(np.rint(127.5+current*(1-strength)
                                        +127.5*cv2.resize(component,dims)),0,255)
        if name=="Body":
            # The UHS rim spans the fitted graft and the host body UV tile.
            # The graft side was already projected in graft_layers.composite.
            with Image.open(a.uhs_detail/"gtg_rear_skin_detail.png") as im:
                rgba=np.asarray(im.convert("RGBA").resize((w,h),Image.Resampling.LANCZOS),dtype="f4")/255
            tint=rgba[:,:,:3]
            tint=np.where(tint<=.04045,tint/12.92,((tint+.055)/1.055)**2.4)
            gain=1+rgba[:,:,3:]*(tint-1)
            for base_color,slot,label in ((clean,COLOR,"complexion"),(damage,"g_tNdFetchBaseColor02Map","wear-color")):
                srgb=np.clip(base_color/255,0,1)
                lin=np.where(srgb<=.04045,srgb/12.92,((srgb+.055)/1.055)**2.4)*gain
                corrected=np.where(lin<=.0031308,lin*12.92,1.055*lin**(1/2.4)-.055)
                slots[slot]=encode(out,stem+"-"+label,corrected*255,color_fmt,a.texconv)
            with Image.open(a.uhs_detail/"gtg_rear_skin_relief.png") as im:
                relief=np.asarray(im.convert("RGB").resize(dims,Image.Resampling.LANCZOS),dtype="f4")/127.5-1
            relief[:,:,1]*=-1
            xy=packed[:,:,1:3].astype("f4")/127.5-1
            base_normal=np.dstack((xy,np.sqrt(np.maximum(0,1-(xy**2).sum(2)))))
            combined=unit(base_normal+cv2.resize(rgba[:,:,3],dims)[:,:,None]*(relief-[0,0,1]))
            packed[:,:,1:3]=np.rint((combined[:,:,:2]+1)*127.5)
        if name=="Body":
            collar.constrain_normals(packed,geometry,t,b)
        nrm=np.empty_like(packed)
        nrm[:,:,:2]=packed[:,:,1:3]
        nrm[:,:,2]=255
        native_normal=encode(out,stem+"-skin-normal",nrm,"BC5_UNORM",a.texconv)
        slots["g_tNdFetchWrinkleBaseNormalMap"]=native_normal
        slots["g_tNdFetchNormal01Map"]=native_normal
        if name in ("Body","Skin Transition"):
            match_face_edge(packed,join if name=="Body" else welded,face,a.textures,[(PACK,"R")])
        if native_skin:
            for slot in ("g_tNdFetchCWetnessMask04Map","g_tNdFetchMudMask04Map",
                         "g_tNdFetchDirtMask04Map","g_tNdFetchspecularMask04Map"):
                with Image.open(slots[slot]["file"]) as im:
                    values=np.array(im.convert("L"))
                size=(values.shape[1],values.shape[0])
                detail_key="g_tNdFetchSkinSweat04Map" if slot=="g_tNdFetchCWetnessMask04Map" else slot
                if detail_key in ref.surface:
                    values=values.astype("f4")+ref.weather_detail(detail_key,world,size)
                if name=="Arms" and slot in ("g_tNdFetchCWetnessMask04Map","g_tNdFetchspecularMask04Map"):
                    values=transfer_arm(values.astype("f4"),"sweat" if slot=="g_tNdFetchCWetnessMask04Map" else "spec")
                if edge is not None:
                    fade=cv2.resize(neck,size)
                    values=values*(1-fade)+cv2.resize(edge[slot][:,:,0],size)*fade
                values=np.clip(np.rint(values),0,255).astype("u1")[:,:,None]
                if name=="Body":
                    match_face_edge(values,join,face,a.textures,[(slot,"R")])
                slots[slot]=encode(out,stem+"-collar-"+slot,values[:,:,0],"BC4_UNORM",a.texconv)
        slots[PACK]=encode(out,stem+"-contact-normal",packed,"BC7_UNORM",a.texconv)
        print("Authored",name,flush=True)
    (out/"skin-inputs.json").write_text(json.dumps(profiles,indent=2)+"\n")


if __name__=="__main__":
    main()
