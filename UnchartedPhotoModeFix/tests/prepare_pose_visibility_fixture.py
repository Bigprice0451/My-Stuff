"""Independent NumPy skin/raycast oracle from a retained real native solve.

This is an offline numerical regression fixture, not current game acceptance.
The capture's attachment failure is unrelated to its copied parent skin output.
"""
import hashlib
import json
from pathlib import Path
import struct
import sys

ROOT=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(ROOT.parent/'analysis-libs'),str(ROOT.parent/'PoseLibrary')]
import numpy as np
from surface_geometry import load_surfaces,load_head_surfaces,skin,solved_matrices
from native_pose_format import load_skeleton
from export_pose_editor_surface import region,input_mask

SOURCE=ROOT.parent/'PoseLibrary/18AF-live-52784-repeated-move-failure.json'
OUTPUT=ROOT/'tests/fixtures/pose_visibility_native.bin'

def prepare():
    if hashlib.sha256(SOURCE.read_bytes()).hexdigest()!='32c35a3b1861f326f5c8e7fb7abf2f4b9dbfec6e3624558c4ec7562cedb21a63':
        raise ValueError('Retained native solve fixture changed')
    payload=json.loads(SOURCE.read_text());state=payload['runtime'];cloth=state['cloth']
    if cloth['segment_mask']!=0x8f or not cloth['verified']:raise ValueError('Native fixture is not a complete accepted parent solve')
    raw=np.array(state['cloth.solved']['world']).reshape(651,16)
    present=np.asarray(cloth['present'],bool)
    matrices=solved_matrices([row if present[i] else None for i,row in enumerate(raw)])
    names={n.index:n.name for n in load_skeleton().nodes.values()}
    points=[];triangles=[];owners=[]
    for surface in load_surfaces()+load_head_surfaces():
        vertices=skin(surface,matrices);offset=sum(len(v) for v in points);points.append(vertices)
        triangles.append(surface.triangles+offset)
        votes=np.zeros((len(vertices),28))
        for v,b,w in zip(surface.vertex_indices,surface.bone_indices,surface.weights):votes[v,region(names[int(b)])]+=w
        owners.extend(np.argmax(votes[surface.triangles].sum(axis=1),axis=1))
    points=np.concatenate(points);triangles=np.concatenate(triangles);owners=np.asarray(owners)
    a,b,c=np.moveaxis(points[triangles],1,0);ab=b-a;ac=c-a
    center=(points.min(axis=0)+points.max(axis=0))*.5
    root=np.asarray(cloth['object_root']).reshape(4,4).T
    query=[];hidden=0
    bones=[3,4,5,6,7,8,9,26,27,28,29,30,31,32,33,34,35,36,37,42,43,44,49,50,279,280,303,304]
    for direction in ((x,y,z) for x in (-1,0,1) for y in (-1,0,1) for z in (-1,0,1) if (x,y,z)!=(0,0,0)):
        origin=center+np.array(direction)*3
        for bone in bones:
            target=matrices[bone,:3,3];delta=target-origin;length=np.linalg.norm(delta);ray=delta/length
            p=np.cross(ray,ac);det=np.einsum('ij,ij->i',ab,p)
            good=np.abs(det)>1e-12;reciprocal=np.divide(1,det,out=np.zeros_like(det),where=good)
            t=origin-a;u=np.einsum('ij,ij->i',t,p)*reciprocal;q=np.cross(t,ab)
            v=q@ray*reciprocal;distance=np.einsum('ij,ij->i',ac,q)*reciprocal
            good&=(u>=0)&(u<=1)&(v>=0)&(u+v<=1)&(distance>.0001)&(distance<length-.0005)
            distance=np.where(good,distance,np.inf);nearest=int(np.argmin(distance));mask=input_mask(names[bone])
            visible=not np.isfinite(distance[nearest]) or bool(mask&(1<<int(owners[nearest])))
            hidden+=not visible
            world_origin=(root@np.r_[origin,1])[:3];world_target=(root@np.r_[target,1])[:3]
            query.append(struct.pack('<6fIB',*world_origin,*world_target,mask,int(visible)))
    data=b'CHLVIS01'+raw.astype('<f4').tobytes()+present.astype('u1').tobytes()+np.asarray(cloth['object_root'],dtype='<f4').tobytes()
    data+=struct.pack('<I',len(query))+b''.join(query)
    OUTPUT.parent.mkdir(exist_ok=True);OUTPUT.write_bytes(data)
    OUTPUT.with_suffix('.json').write_text(json.dumps(dict(source=str(SOURCE),source_sha256=hashlib.sha256(SOURCE.read_bytes()).hexdigest(),
        fixture_sha256=hashlib.sha256(data).hexdigest(),queries=len(query),hidden=hidden,
        validation='Offline NumPy oracle of retained native parent geometry; not new live validation'),indent=2)+'\n')
    print('Visibility native fixture:',len(query),'camera/point checks;',hidden,'occluded')

if __name__=='__main__':prepare()
