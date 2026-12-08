"""Bake exposed retail arm skin into the fitted UV layout at native resolution."""
import argparse
from pathlib import Path
import numpy as np
import cv2
from bake_skin import raster, smooth
from build_appearance import game_tangents
from pak_material import Pak
from retail_arms import RetailArms, unit


def sample(image, uv):
    # Texture coordinates are downwards-positive in the native stream.
    h,w=image.shape[:2]
    p=np.clip(uv*[w,h]-.5,[0,0],[w-1,h-1])
    x,y=p.astype(int).T
    tx,ty=(p-np.floor(p)).T[:,:,None]
    xx,yy=np.minimum(x+1,w-1),np.minimum(y+1,h-1)
    return (image[y,x]*(1-tx)+image[y,xx]*tx)*(1-ty)+(image[yy,x]*(1-tx)+image[yy,xx]*tx)*ty


def bake(pak, texture_dir, arm, output):
    donor=RetailArms(Pak(pak))
    keys=("g_tNdFetchBaseColor01Map","g_tNdFetchBaseColor02Map","g_tNdFetchPack_AO_NR_01Map",
          "g_tNdFetchspecularMask04Map","g_tNdFetchSkinSweat04Map")
    images=[donor.image(texture_dir,k) for k in keys]
    size=2048
    with np.load(arm) as src:
        pos=src["position"].view("<f4").reshape(-1,3)
        normal=unit(src["normal"].view("i1").reshape(-1,4)[:,:3].astype(float))
        tangent=np.frombuffer(game_tangents(src),"i1").reshape(-1,4)
        t=unit(tangent[:,:3].astype(float))
        b=unit(np.cross(normal,t))*(-np.sign(tangent[:,3,None]))
        tri=src["indices"].view("<u2").reshape(-1,3)
        uv=src["uv"].view("<f2").reshape(-1,2).astype(float);uv[:,1]=1-uv[:,1]
        world,mask=raster(pos,tri,uv[tri],size)
        frame=[raster(axis,tri,uv[tri],size)[0].reshape(-1,3) for axis in (normal,t,b)]
    all_points=world.reshape(-1,3)
    coverage=mask.ravel().astype(bool)
    selection=np.flatnonzero(coverage&(np.abs(all_points[:,0])>.175))
    out=np.zeros((size*size,12),dtype="u1")
    for start in range(0,len(selection),2048):
        idx=selection[start:start+2048]
        points=all_points[idx]
        n,t,b=(unit(axis[idx]) for axis in frame)
        corners,bary,dist=donor.project(points,n)
        interp=lambda a:np.einsum("ij,ijk->ik",bary,a[corners])
        tc=interp(donor.uv)
        color,worn,nr,spec,sweat=(sample(img,tc) for img in images)
        native_n=unit(interp(donor.normal))
        native_t=unit(interp(donor.tangent))
        native_b=unit(interp(donor.bitangent))
        xy=nr[:,1:3]/127.5-1
        shade=unit(native_n*np.sqrt(np.maximum(0,1-(xy**2).sum(1,keepdims=True)))+
                   native_t*xy[:,:1]+native_b*xy[:,1:])
        local=np.column_stack(((shade*t).sum(1),(shade*b).sum(1)))
        align=np.sum(native_n*n,axis=1)
        fade=smooth(.176,.235,np.abs(points[:,0]))*(1-smooth(.026,.068,dist))*smooth(.20,.65,align)
        data=np.column_stack((color,worn,nr[:,0],(np.clip(local,-1,1)+1)*127.5,spec[:,0],sweat[:,0],fade*255))
        out[idx]=np.clip(np.rint(data),0,255).astype("u1")
    elbow=coverage&(np.abs(all_points[:,0])>.29)&(np.abs(all_points[:,0])<.38)&(all_points[:,1]>1.10)&(all_points[:,1]<1.25)
    if elbow.sum()<100 or np.median(out[elbow,11])<200:raise ValueError("Retail transfer missed the fitted elbow")
    _,labels=cv2.distanceTransformWithLabels(1-mask,cv2.DIST_L2,5,labelType=cv2.DIST_LABEL_PIXEL)
    lut=np.empty(labels.max()+1,dtype=int)
    lut[labels.ravel()[coverage]]=np.flatnonzero(coverage)
    out=out[lut[labels]]
    output.parent.mkdir(parents=True,exist_ok=True)
    stage=output.with_suffix(".building")
    with stage.open("wb") as f:np.savez_compressed(f,clean=out[:,:,:3],worn=out[:,:,3:6],packed=out[:,:,6:9],
                                      spec=out[:,:,9],sweat=out[:,:,10],weight=out[:,:,11])
    stage.replace(output)
    print(f"Projected {len(selection)} native-resolution texels, including {elbow.sum()} elbow texels.")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("pak","textures","arm","output"):parser.add_argument(name,type=Path)
    args=parser.parse_args()
    bake(args.pak,args.textures,args.arm,args.output)

