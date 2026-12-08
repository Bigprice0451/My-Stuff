"""Continue the retail head's UVs over the two fitted neck rings."""
from pathlib import Path

import numpy as np
from scipy.spatial import cKDTree


RINGS = ("Skin Transition", "G9 Head")


class CollarProjection:
    def __init__(self, pak):
        mesh = pak.pointer(pak.geometry()+40)+11*176
        streams = pak.pointer(mesh+56)
        n, count = pak.unpack("<II", mesh+36)
        xyz = np.frombuffer(pak.data,"<f4",n*3,pak.pointer(streams+16)).reshape(-1,3)
        uv = np.frombuffer(pak.data,"<f2",n*2,pak.pointer(streams+40)).reshape(-1,2)
        tri = np.frombuffer(pak.data,"<u2",count,pak.pointer(mesh+72)).reshape(-1,3)
        tri = tri[xyz[tri,1].max(axis=1)<1.54]
        self.xyz = xyz[tri].astype(float)
        self.uv = uv[tri].astype(float)
        self.tree = cKDTree(self.xyz.mean(axis=1))

    def project(self, points, *, with_distance=False):
        # Evaluate the closest point on each candidate triangle, including
        # its edges. UVs are interpolated only inside one native UV island.
        _, candidates = self.tree.query(points,k=min(32,len(self.xyz)))
        tri = self.xyz[candidates]
        a,b,c = tri[:,:,0],tri[:,:,1],tri[:,:,2]
        ab,ac,ap = b-a,c-a,points[:,None]-a
        dot = lambda u,v: np.sum(u*v,axis=-1)
        aa,bb,cc = dot(ab,ab),dot(ab,ac),dot(ac,ac)
        det = np.maximum(aa*cc-bb*bb,1e-20)
        s=(cc*dot(ap,ab)-bb*dot(ap,ac))/det
        t=(aa*dot(ap,ac)-bb*dot(ap,ab))/det
        weights=[np.stack((1-s-t,s,t),axis=-1)]
        for u,v in ((0,1),(1,2),(2,0)):
            edge=tri[:,:,v]-tri[:,:,u]
            f=np.clip(dot(points[:,None]-tri[:,:,u],edge)/np.maximum(dot(edge,edge),1e-20),0,1)
            w=np.zeros_like(weights[0])
            w[:,:,u],w[:,:,v]=1-f,f
            weights.append(w)
        weights=np.stack(weights,axis=2)
        projected=np.einsum("nkij,nkjd->nkid",weights,tri)
        dist=np.sum((projected-points[:,None,None])**2,axis=-1)
        dist[:,:,0]=np.where(weights[:,:,0].min(axis=-1)>=0,dist[:,:,0],np.inf)
        row=np.arange(len(points))
        face,feature=np.unravel_index(dist.reshape(len(points),-1).argmin(axis=1),dist.shape[1:])
        uv=np.einsum("ni,nid->nd",weights[row,face,feature],self.uv[candidates[row,face]])
        if with_distance:
            return uv,np.sqrt(dist[row,face,feature])
        return uv


def joined_head(pak, streams, folder, section="joined"):
    """Weld the collar to its face by position, weights, material UV and normal."""
    if section not in ("joined", "face", "collar"):
        raise ValueError("Unknown head section " + section)
    projection=CollarProjection(pak)
    verts={}
    boundary={}
    data={key:bytearray() for key in ("position","normal","bitangent","uv","indices","influences","weights")}
    for part in ("Native Head",*RINGS):
        with np.load(Path(folder)/streams[part]["file"]) as src:
            xyz=src["position"].view("<f4").reshape(-1,3)
            uv=src["uv"].view("<f2").reshape(-1,2)
            normals=src["normal"].view("i1").reshape(-1,4)
            # NPZ members are decompressed on access. Read the joint buffer
            # once before walking thousands of triangle corners.
            packed_weights=src["weights"]
            skin=src["influences"].view("<u4").reshape(-1,2)
            tris=src["indices"].view("<u2").reshape(-1,3)
            if section == "face" and part in RINGS:
                continue
            if section == "collar" and part == "Native Head":
                # The fitted ring still needs the correct copy at a split native UV.
                for point,coord in zip(xyz,uv):
                    if point[1]<1.5:
                        boundary.setdefault(tuple(point.round(5)),[]).append(coord.copy())
                continue
            projected=uv.copy() if part=="Native Head" else projection.project(xyz).astype("<f2")
            faces=[]
            for face in tris:
                corners=[]
                for idx in face:
                    pos=tuple(xyz[idx].round(5))
                    coord=projected[idx]
                    if part!="Native Head" and pos in boundary:
                        # Pick the correct copy at the native neck UV seam.
                        coord=min(boundary[pos],key=lambda v:np.linalg.norm(v.astype(float)-coord))
                    count,offset=map(int,skin[idx])
                    weights=packed_weights[offset:offset+4*count].tobytes()
                    key=(pos,coord.tobytes(),normals[idx].tobytes(),weights)
                    if key not in verts:
                        verts[key]=len(verts)
                        data["position"].extend(xyz[idx].tobytes())
                        data["uv"].extend(coord.tobytes())
                        data["normal"].extend(normals[idx].tobytes())
                        data["bitangent"].extend(bytes(4))  # Recomputed from joined UVs by game_tangents.
                        data["influences"].extend(np.array((count,len(data["weights"])),dtype="<u4").tobytes())
                        data["weights"].extend(weights)
                        if part=="Native Head" and xyz[idx,1]<1.5:
                            boundary.setdefault(pos,[]).append(coord.copy())
                    corners.append(verts[key])
                faces.append(corners)
            if len(verts)>65535:
                raise ValueError("Joined head exceeds the native index range")
            data["indices"].extend(np.array(faces,dtype="<u2").tobytes())
    return {k:np.frombuffer(v,"u1") for k,v in data.items()}

def body_join(pak, streams, folder):
    """Expose the new, lower neck join to the colour and weather mask bakers."""
    projection=CollarProjection(pak)
    positions,indices,uvs,groups=[],[],[],[]
    offset=0
    for group,part in enumerate(("G9 Head","Body")):
        with np.load(Path(folder)/streams[part]["file"]) as src:
            xyz=src["position"].view("<f4").reshape(-1,3)
            tri=src["indices"].view("<u2").reshape(-1,3)
            tc=projection.project(xyz).astype("<f2").astype(float) if group==0 else src["uv"].view("<f2").reshape(-1,2).astype(float)
            tc[:,1]=1-tc[:,1]
            positions.append(xyz)
            indices.append(tri.astype(int)+offset)
            uvs.append(tc[tri])
            groups.extend([group]*len(tri))
            offset+=len(xyz)
    return {"positions":np.concatenate(positions),"indices":np.concatenate(indices),"uv":np.concatenate(uvs),
            "surfaces":np.array(groups),"materials":np.array(["Native Head","Skin Transition"])}
