"""Project retail arm texels and elbow skin weights onto the fitted game mesh."""
import numpy as np
from scipy.spatial import cKDTree
import cv2
from PIL import Image

from bake_skin import smooth


def unit(x):
    return x/np.maximum(np.linalg.norm(x,axis=-1,keepdims=True),1e-10)


class RetailArms:
    def __init__(self,pak):
        points=[]; tex=[]; normals=[]; tangents=[]; triangles=[]
        self.weights=[]
        self.pak=pak
        meshes=pak.pointer(pak.geometry()+40)
        for ordinal in (9,10):
            m=meshes+ordinal*176
            self.material=pak.material(pak.pointer(m+80))
            if "chloe-arms:" not in self.material["name"]:
                raise ValueError("Expected original exposed arm geometry")
            n,index_count=pak.unpack("<II",m+36)
            rows=pak.pointer(m+56)
            def channel(i,dtype,width):
                return np.frombuffer(pak.data,dtype,n*width,pak.pointer(rows+24*i+16)).reshape(-1,width)
            pos=channel(0,"<f4",3)
            tri=np.frombuffer(pak.data,"<u2",index_count,pak.pointer(m+72)).reshape(-1,3).astype(int)
            triangles.append(tri+len(self.weights))
            points.append(pos);tex.append(channel(1,"<f2",2));normals.append(channel(2,"i1",4));tangents.append(channel(3,"i1",4))
            skin=pak.pointer(m+104)
            records=np.frombuffer(pak.data,"<u4",n*2,pak.pointer(skin+16)).reshape(-1,2)
            buf=np.frombuffer(pak.data,"<u4",pak.unpack("<I",skin+4)[0],pak.pointer(skin+24))
            self.weights.extend([buf[offset//4:offset//4+count] for count,offset in records])
        self.pos=np.concatenate(points)
        self.uv=np.concatenate(tex).astype(float)
        self.normal=unit(np.concatenate(normals)[:,:3].astype(float))
        t=np.concatenate(tangents)
        self.tangent=unit(t[:,:3].astype(float))
        self.bitangent=unit(np.cross(self.normal,self.tangent))*(-np.sign(t[:,3,None]))
        self.tri=np.concatenate(triangles)
        self.tri=self.tri[np.abs(self.pos[self.tri,0]).min(1)>.16]
        self.xyz=self.pos[self.tri]
        self.face_normal=unit(self.normal[self.tri].mean(1))
        self.tree=cKDTree(self.xyz.mean(1))

    def project(self,points,normals):
        """Closest point inside the donor triangle, accounting for skin orientation."""
        _,candidates=self.tree.query(points,k=12)
        tri=self.xyz[candidates]
        a,b,c=tri[:,:,0],tri[:,:,1],tri[:,:,2]
        ab,ac,ap=b-a,c-a,points[:,None]-a
        dot=lambda x,y:np.sum(x*y,axis=-1)
        aa,bb,cc=dot(ab,ab),dot(ab,ac),dot(ac,ac)
        det=np.maximum(aa*cc-bb*bb,1e-22)
        s=(cc*dot(ap,ab)-bb*dot(ap,ac))/det
        t=(aa*dot(ap,ac)-bb*dot(ap,ab))/det
        bary=[np.stack((1-s-t,s,t),axis=-1)]
        for u,v in ((0,1),(1,2),(2,0)):
            edge=tri[:,:,v]-tri[:,:,u]
            q=np.clip(dot(points[:,None]-tri[:,:,u],edge)/np.maximum(dot(edge,edge),1e-18),0,1)
            w=np.zeros_like(bary[0]);w[:,:,u]=1-q;w[:,:,v]=q
            bary.append(w)
        weights=np.stack(bary,axis=2)
        closest=np.einsum("nkij,nkjd->nkid",weights,tri)
        dist2=np.sum((closest-points[:,None,None])**2,axis=-1)
        dist2[:,:,0]=np.where(weights[:,:,0].min(-1)>=0,dist2[:,:,0],np.inf)
        alignment=np.clip(dot(self.face_normal[candidates],normals[:,None]),-1,1)
        score=dist2+(.014*(1-alignment))[:,:,None]**2
        row=np.arange(len(points))
        k,edge=np.unravel_index(score.reshape(len(points),-1).argmin(1),score.shape[1:])
        return self.tri[candidates[row,k]],weights[row,k,edge],np.sqrt(dist2[row,k,edge])

    def elbow_weights(self,src):
        pos=src["position"].view("<f4").reshape(-1,3)
        n=unit(src["normal"].view("i1").reshape(-1,4)[:,:3].astype(float))
        influence=src["influences"].view("<u4").reshape(-1,2)
        old=src["weights"].view("<u4")
        side=np.abs(pos[:,0])
        mask=smooth(.21,.27,side)*(1-smooth(.405,.475,side))
        selected=np.flatnonzero(mask>0)
        tri,w,dist=self.project(pos[selected],n[selected])
        replacements={}
        limit=(1<<22)-1
        for i,corners,wt,gap in zip(selected,tri,w,dist):
            mix=mask[i]*(1-smooth(.018,.060,gap))
            if mix<=0:continue
            count,offset=influence[i]
            sets=[(old[offset//4:offset//4+count],1-mix)]
            sets.extend((self.weights[v],mix*k) for v,k in zip(corners,wt))
            merged={}
            for vals,scale in sets:
                for code in vals:
                    bone=int(code)>>22
                    merged[bone]=merged.get(bone,0.)+scale*int(code&limit)
            weights=sorted(merged.items(),key=lambda item:-item[1])[:8]
            total=sum(v for _,v in weights)
            pairs=[(bone,round(val/total*limit)) for bone,val in weights if val>0]
            pairs[0]=(pairs[0][0],pairs[0][1]+limit-sum(v for _,v in pairs))
            replacements[i]=[(bone<<22)|v for bone,v in pairs if v]
        if not replacements:raise ValueError("No matching elbow skin weights")
        records=[];packed=[]
        for i,(count,offset) in enumerate(influence):
            row=replacements.get(i,old[offset//4:offset//4+count])
            records.extend((len(row),len(packed)*4));packed.extend(row)
        return {**dict(src),"weights":np.array(packed,"<u4").view("u1"),
                "influences":np.array(records,"<u4").view("u1")}

    def skin_patch(self,textures):
        # Pick an interior patch of actual forearm skin. Use the same patch
        # across all maps so pigment and pores remain spatially registered.
        mask=np.zeros((2048,2048),np.uint8)
        select=(np.abs(self.xyz[:,:,0]).min(1)>.35)&(np.abs(self.xyz[:,:,0]).max(1)<.49)
        uv=np.rint(self.uv[self.tri[select]]*2048-.5).astype("i4")
        for t in uv:cv2.fillConvexPoly(mask,t,1)
        radius=cv2.distanceTransform(mask,cv2.DIST_L2,5)
        y,x=np.unravel_index(radius.argmax(),radius.shape)
        half=min(96,int(radius[y,x]/1.45))
        if half<20:raise ValueError("No clean forearm swatch")
        return (x-half,y-half,x+half,y+half)

    def image(self,texture_dir,slot):
        with Image.open(texture_dir/(self.material["textures"][slot]["hash"]+".png")) as im:
            return np.asarray(im.convert("RGB"))

