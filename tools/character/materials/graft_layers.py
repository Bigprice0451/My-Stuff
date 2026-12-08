"""Flatten the two DAZ graft geoshells on the native skin UVs."""
import cv2
import numpy as np
from PIL import Image
from bake_skin import raster


def unit(values):
    return values/np.maximum(np.linalg.norm(values,axis=-1,keepdims=True),1e-9)


def tangent_basis(xyz,uv):
    e1,e2=xyz[:,1]-xyz[:,0],xyz[:,2]-xyz[:,0]
    du,dv=uv[:,1]-uv[:,0],uv[:,2]-uv[:,0]
    det=du[:,0]*dv[:,1]-du[:,1]*dv[:,0]
    sign=np.where(det<0,-1,1)[:,None]
    normal=unit(np.cross(e1,e2))
    tangent=unit((e1*dv[:,1,None]-e2*du[:,1,None])*sign)
    bitangent=np.cross(normal,tangent)*sign
    return np.stack([tangent,bitangent,normal],axis=2)


def composite(name,scene,surface,indices,color_file,normal_file,resolve,output,detail):
    size=1024
    uv=surface["uv"][indices]
    xyz=surface["positions"][surface["indices"][indices]]
    n=len(indices)
    corners=np.zeros((n,3,3),np.float32)
    corners[:,:,0]=np.arange(n)[:,None]
    corners[:,1,1]=1
    corners[:,2,2]=1
    grid,coverage=raster(corners.reshape(-1,3),np.arange(n*3).reshape(-1,3),uv,size)
    if not coverage.any():raise ValueError("Empty graft surface "+name)
    valid=coverage!=0
    _,labels=cv2.distanceTransformWithLabels(1-coverage,cv2.DIST_L2,5,labelType=cv2.DIST_LABEL_PIXEL)
    nearest=np.zeros(labels.max()+1,np.int32)
    nearest[labels[valid]]=np.flatnonzero(valid)
    grid=grid.reshape(-1,3)[nearest[labels]]
    chosen=np.rint(grid[:,:,0]).astype(np.int32)
    bary=np.stack([1-grid[:,:,1]-grid[:,:,2],grid[:,:,1],grid[:,:,2]],axis=2)
    target=tangent_basis(xyz,uv)
    def coordinates(layer_uv):
        return np.einsum("...i,...ij->...j",bary,layer_uv[chosen])
    def sample(path,coords,mode):
        with Image.open(path) as im: pixels=np.asarray(im.convert(mode))
        h,w=pixels.shape[:2]
        u=np.float32((coords[:,:,0]%1)*w-.5)
        v=np.float32((1-coords[:,:,1]%1)*h-.5)
        return cv2.remap(pixels,u,v,cv2.INTER_LINEAR,borderMode=cv2.BORDER_WRAP).astype(np.float32)/255.
    def normal_map(path,coords,basis):
        sampled=unit(sample(path,coords,"RGB")*2-1)
        rotation=np.einsum("nji,njk->nik",target,basis)
        return unit(np.einsum("...ij,...j->...i",rotation[chosen],sampled))
    def linear(c):
        return np.where(c<=.04045,c/12.92,((c+.055)/1.055)**2.4)
    original=surface["original_uv"][indices]
    coords=coordinates(original)
    color=linear(sample(color_file,coords,"RGB"))
    normal=normal_map(normal_file,coords,tangent_basis(xyz,original))
    # UHS uses independent UVs for the base and both fitted shells. Carry
    # visibility through the same alpha composition as their painted colour.
    cavity_channels={"GP_Vagina":(0,3,4),"GP_Rectum":(1,6,5)}.get(name)
    def visibility(channel,coords):
        atlas="gtg_cavity_occlusion.png" if channel<4 else "gtg_cavity_shell_occlusion.png"
        return sample(detail/atlas,coords,"RGBA")[:,:,channel%4]
    light=visibility(cavity_channels[0],coords) if cavity_channels else None
    layers=[]
    ordering=[]
    for layer in ("Minora","Majora"):
        ident="GoldenPalace_G9_Shell_"+layer
        modifier=next(m for m in scene["scene"]["modifiers"] if m.get("parent")=="#"+ident and m["id"].startswith("Offset"))
        definition=next(m for m in scene["modifier_library"] if m["id"]==modifier["url"].lstrip("#"))
        value=next(x["channel"] for e in definition["extra"] for x in e.get("channels",[]) if x["channel"]["id"]=="Value")
        ordering.append((value["current_value"],layer))
    for distance,layer in sorted(ordering):
        node=next(node for node in scene["scene"]["nodes"] if node["id"]=="GoldenPalace_G9_Shell_"+layer)
        geom="#"+node["geometries"][0]["id"]
        mat=next(mat for mat in scene["scene"]["materials"] if mat["geometry"]==geom and mat["groups"][0].endswith("_"+name))
        channels={x["channel"]["id"]:x["channel"] for e in mat.get("extra",[]) for x in e.get("channels",[])}
        diffuse=mat["diffuse"]["channel"]
        opacity=channels["Cutout Opacity"]
        coords_uv=surface[layer.lower()+"_uv"][indices]
        coords=coordinates(coords_uv)
        alpha=(sample(resolve(opacity["image_file"]),coords,"L")*opacity.get("current_value",1))[:,:,None]
        overlay=linear(sample(resolve(diffuse["image_file"]),coords,"RGB"))*np.array(diffuse.get("current_value",[1,1,1]),np.float32)
        if cavity_channels:
            layer_light=visibility(cavity_channels[1 if layer=="Majora" else 2],coords)
            light=light*(1-alpha[:,:,0])+layer_light*alpha[:,:,0]
        skin_normal=normal_map(resolve(channels["Normal Map"]["image_file"]),coords,tangent_basis(xyz,coords_uv))
        color=color*(1-alpha)+overlay*alpha
        normal=unit(normal*(1-alpha)+skin_normal*alpha)
        layers.append({"layer":layer,"offset_cm":distance,"opacity":opacity.get("current_value",1),
                       "mean_effective_opacity":float(alpha[:,:,0][valid].mean())})
    if name=="GP_Torso_Back":
        coords=coordinates(original)
        pigment=sample(detail/"gtg_rear_skin_detail.png",coords,"RGBA")
        alpha=pigment[:,:,3:]
        color*=1-alpha+alpha*linear(pigment[:,:,:3])
        relief=normal_map(detail/"gtg_rear_skin_relief.png",coords,tangent_basis(xyz,original))
        normal=unit(normal+alpha*(relief-[0,0,1]))
    if light is not None:
        if light[valid].min()>.15 or light[valid].max()<.85:
            raise ValueError("UHS graft mask misses its deep wall or exposed rim on "+name)
        # Match the UHS direct-light contribution in linear light. Lost
        # Legacy's packed AO remains available for its own ambient lighting.
        color*=light[:,:,None]
    srgb=np.where(color<=.0031308,color*12.92,1.055*np.power(np.maximum(color,0),1/2.4)-.055)
    def save(data,channel):
        path=output/(name.replace(" ","_")+"-layers-"+channel+".png")
        Image.fromarray(np.rint(np.clip(data,0,1)*255).astype("u1")).save(path)
        return path
    return save(srgb,"color"),save(normal*.5+.5,"normal"),layers
