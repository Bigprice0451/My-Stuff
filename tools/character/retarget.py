"""Retarget the private FBX to the game's rest skeleton without editing either input."""
import argparse
from collections import defaultdict
import json
import re
import sys

import bpy
import numpy as np
from mathutils import Matrix, Vector
from mathutils.kdtree import KDTree


def import_model(path):
    before=set(bpy.data.objects)
    bpy.ops.import_scene.fbx(filepath=path,use_custom_normals=False)
    return [o for o in bpy.context.scene.objects if o not in before]

def group_map():
    lookup=dict(hip="pelvis",pelvis="pelvis",pelvis2="pelvis",spine1="spinea",spine2="spineb",
        spine3="spinec",spine4="spined",neck1="neck",neck2="heada",head="headb",upperteeth="headb",
        lowerjaw="jaw",lowerteeth="jaw",tongue01="tongue_a",tongue03="tongue_b",tongue05="tongue_c")
    for side in ("l_","r_"):
        aliases=dict(thigh="upper_leg",shin="knee",foot="ankle",toes="ball",metatarsal="ball",
            thightwist1="upper_leg_twist_a_helper",thightwist2="upper_leg_twist_b_helper",
            shoulder="clavicle",upperarm="shoulder",forearm="elbow",hand="wrist",pectoral="breast",
            upperarmtwist1="shoulder_twist_a_helper",upperarmtwist2="shoulder_twist_c_helper",
            forearmtwist1="elbow_twist_a_helper",forearmtwist2="elbow_twist_c_helper",eye="eyeball")
        for toe in ("big","index","mid","ring","pinky"):
            for i in "12":aliases[toe+"toe"+i]="toe"
        for src,dst in (("thumb","thumb"),("index","index"),("mid","middle"),("ring","ring"),("pinky","pinky")):
            for i,seg in enumerate("bcd" if src=="pinky" else "abc",1):aliases[src+str(i)]=dst+seg
            if src!="thumb":aliases[src+"metacarpal"]=dst+("_metacarpal" if src!="pinky" else "a")
        lookup.update({side+k:side+v for k,v in aliases.items()})
    return lookup

def bone_position(rig,name):
    return np.array(rig.matrix_world@rig.data.bones[name].head_local)

def build_warp(source,target,names):
    keys=["pelvis","spine1","spine3","spine4","neck1","head"]
    for side in ("l_","r_"):
        keys += [side+n for n in ("thigh","shin","foot","toes","upperarm","forearm","hand","eye",
            "thumb1","thumb3","index1","index3","mid1","mid3","ring1","ring3","pinky1","pinky3")]
    p=np.array([bone_position(source,k) for k in keys])
    q=np.array([bone_position(target,names[k]) for k in keys])
    # A polyharmonic spline matches the actual joints and smoothly carries
    # skin, shells and hair through the same rest-pose coordinate change.
    n=len(keys)
    affine=np.column_stack((np.ones(n),p))
    distances=np.linalg.norm(p[:,None]-p[None,:],axis=2)
    system=np.block([[distances,affine],[affine.T,np.zeros((4,4))]])
    coeff=np.linalg.solve(system,np.vstack((q-p,np.zeros((4,3)))))
    def warp(points):
        npoints=len(points)
        out=np.empty_like(points)
        for start in range(0,npoints,4096):
            block=points[start:start+4096]
            weights=np.linalg.norm(block[:,None]-p[None,:],axis=2)
            out[start:start+len(block)]=block+weights@coeff[:n]+coeff[n]+block@coeff[n+1:]
        return out
    error=float(np.linalg.norm(warp(p)-q,axis=1).max())
    if error>1e-5:raise ValueError("Native skeleton landmark fit failed")
    return warp,error

def native_weights(obj,vertex):
    return {obj.vertex_groups[g.group].name:g.weight for g in vertex.groups if g.weight>1e-6}

def build_face_uv(objects):
    values=[]
    for obj in objects:
        if obj.type!="MESH" or not any(m.name.split(".")[0]=="head" for m in obj.data.materials):continue
        mesh=obj.data
        uv=mesh.uv_layers.active
        for loop in mesh.loops:
            vertex=mesh.vertices[loop.vertex_index]
            values.append((tuple(uv.data[loop.index].uv),native_weights(obj,vertex),tuple(obj.matrix_world@vertex.co)))
    tree=KDTree(len(values))
    for i,(uv,_,_) in enumerate(values):tree.insert((uv[0],uv[1],0),i)
    tree.balance()
    return tree,values

def native_face_groups(obj,face):
    groups=defaultdict(dict)
    tree,points=face
    for poly in obj.data.polygons:
        suffix=obj.data.materials[poly.material_index].name
        if suffix!="Native Head" and not suffix.startswith("KOTLChloeLLOriginalHead_Native Head"):continue
        for li in poly.loop_indices:
            vertex=obj.data.loops[li].vertex_index
            u,v=obj.data.uv_layers.active.data[li].uv
            _,idx,distance=tree.find((u,v,0))
            old=groups.get(vertex)
            if not old or distance<old[0]:groups[vertex]=(distance,points[idx][1],points[idx][2])
    return groups


def fit_native_head(body, warp, face):
    # The product graft is cropped from the retail face. The skeleton alone
    # cannot locate its eyelids and lips precisely enough for the game's
    # eye, lash and tooth meshes. Recover that fit from homologous UVs.
    pairs=native_face_groups(body,face)
    anchors=[(i,target) for i,(distance,_,target) in pairs.items() if distance<.0007]
    source=warp(np.array([tuple(body.matrix_world@body.data.vertices[i].co) for i,_ in anchors]))
    target=np.array([t for _,t in anchors])
    affine=np.c_[source,np.ones(len(source))]
    keep=np.ones(len(source),dtype=bool)
    for _ in range(3):
        fit=np.linalg.lstsq(affine[keep],target[keep],rcond=None)[0]
        residual=target-affine@fit
        keep=np.linalg.norm(residual,axis=1)<.009
    if keep.sum()<4000:raise ValueError("Too few homologous retail facial vertices")
    source,residual=source[keep],residual[keep]
    neighbors=KDTree(len(source))
    for i,pos in enumerate(source):neighbors.insert(Vector(pos.tolist()),i)
    neighbors.balance()
    def correct(points):
        result=points.copy()
        for i,p in enumerate(points):
            if p[2]<1.30:continue
            found=neighbors.find_n(Vector(p.tolist()),12)
            distance=found[0][2]
            # Keep the neck and shoulders welded while retaining the fitted
            # upper-body shape away from the edge of the face.
            blend=float(np.clip(1-distance/.12,0,1)) if p[2]<1.55 else 1.
            blend=blend*blend*(3-2*blend)
            if blend<=0:continue
            local_weight=np.array([1/(.0003+d)**2 for _,_,d in found])
            local=np.average(residual[[j for _,j,_ in found]],axis=0,weights=local_weight)
            result[i]+=blend*(p@fit[:3]+fit[3]+local-p)
        return result
    stats={"anchor_count":int(keep.sum()),"matched_uv_vertices":len(anchors)}
    return correct,stats

def native_glute_groups(meshes):
    samples=[]
    for obj in meshes:
        if obj.type!="MESH" or not obj.name.startswith("pants_lod0Shape"):continue
        for vertex in obj.data.vertices:
            pos=obj.matrix_world@vertex.co
            if .70<pos.z<1.10:
                w=native_weights(obj,vertex)
                samples.append((pos,w.get("l_upper_leg_rear_helper",0),w.get("r_upper_leg_rear_helper",0)))
    if not samples:raise ValueError("Missing retail trousers for rear-helper weights")
    tree=KDTree(len(samples))
    for i,(p,_,_) in enumerate(samples):tree.insert(p,i)
    tree.balance()
    return tree,samples

def map_weights(obj,source,i,pos,face,glutes,lookup,rig):
    if i in face:
        return face[i][1]
    result=defaultdict(float)
    for g in source[i]:
        name=re.sub(r"\.\d+$","",g[0]).removeprefix("kotl_ll_")
        joint=lookup.get(name)
        if joint is None:
            if re.search(r"rectum|anus|labium|clit|vagina|tentacle|urethra|monsveneris",name,re.I):
                joint="pelvis"
            else:
                # Auxiliary eyelid/brow geometry uses the nearest skin-weight
                # record in the native head, which carries the full facial rig.
                joint="headb"
        if joint not in rig.data.bones:raise KeyError(joint)
        result[joint]+=g[1]
    if .70<pos[2]<1.10 and (result["pelvis"]>.001 or any("upper_leg" in b for b in result)):
        tree,samples=glutes
        neighbors=tree.find_n(Vector(pos.tolist()),5)
        total=sum(1/max(.003,d) for _,_,d in neighbors)
        w=[sum(samples[j][side]/max(.003,d) for _,j,d in neighbors)/total for side in (1,2)]
        for joint in list(result):result[joint]*=max(0,1-sum(w))
        for stem,mass in zip(("l","r"),w):result[stem+"_upper_leg_rear_helper"]+=mass
    return result

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for k in ("source","stock_body","stock_head","output","report"):parser.add_argument(k)
    a=parser.parse_args(sys.argv[sys.argv.index("--")+1:])
    bpy.ops.wm.read_factory_settings(use_empty=True)
    private=import_model(a.source)
    source=next(o for o in private if o.type=="ARMATURE")
    stock=import_model(a.stock_body)
    rig=next(o for o in stock if o.type=="ARMATURE")
    head=import_model(a.stock_head)
    lookup=group_map()
    warp,fit=build_warp(source,rig,lookup)
    face=build_face_uv(head)
    body=next(o for o in private if o.name=="Genesis9.Shape")
    face_fit,face_stats=fit_native_head(body,warp,face)
    glutes=native_glute_groups(stock)
    summary={"max_joint_error_metres":fit,"native_head_fit":face_stats,"meshes":{}}
    output=[]
    body_weights=[]
    body_tree=None
    candidates=sorted((o for o in private if o.type=="MESH"),key=lambda obj:obj.name!="Genesis9.Shape")
    for obj in candidates:
        mesh=obj.data
        bind=obj.matrix_world.copy()
        source_weights=[[(obj.vertex_groups[g.group].name,g.weight) for g in v.groups if g.weight>1e-7] for v in mesh.vertices]
        positions=face_fit(warp(np.array([tuple(bind@v.co) for v in mesh.vertices])))
        face_groups=native_face_groups(obj,face)
        for modifier in list(obj.modifiers):obj.modifiers.remove(modifier)
        obj.vertex_groups.clear()
        obj.parent_type="OBJECT"
        obj.parent_bone=""
        obj.parent=rig
        obj.matrix_world=Matrix.Identity(4)
        groups={}
        totals=defaultdict(float)
        for i,v in enumerate(mesh.vertices):
            v.co=positions[i]
            weights=map_weights(obj,source_weights,i,positions[i],face_groups,glutes,lookup,rig)
            if not any(weights.values()) and obj.name.startswith("GoldenPalace_G9_Shell") and body_tree:
                _,nearest,distance=body_tree.find(Vector(positions[i].tolist()))
                if distance>.012:
                    raise ValueError(f"Shell exceeds the 12 mm conforming distance at {obj.name}/{i}: {distance}")
                weights=body_weights[nearest]
            # Eight strongest normalized influences cover the native mesh
            # writer's variable-length weights without retaining tiny noise.
            top=sorted(((k,w) for k,w in weights.items() if w>1e-6),key=lambda row:-row[1])[:8]
            total=sum(v for _,v in top)
            if total<=0:raise ValueError(f"Unweighted vertex {obj.name}/{i}")
            if obj.name=="Genesis9.Shape":body_weights.append(dict(top))
            for k,w in top:
                if k not in groups:groups[k]=obj.vertex_groups.new(name=k)
                groups[k].add([i],w/total,"REPLACE")
                totals[k]+=w/total
        if obj.name=="Genesis9.Shape":
            body_tree=KDTree(len(positions))
            for i,pos in enumerate(positions):body_tree.insert(Vector(pos.tolist()),i)
            body_tree.balance()
        mod=obj.modifiers.new("Lost Legacy skeleton","ARMATURE")
        mod.object=rig
        mesh.update()
        summary["meshes"][obj.name]={"vertices":len(mesh.vertices),"weighted_joints":len(groups),
            "native_face_uv_vertices":len(face_groups),"motion_weights":{k:totals[k] for k in
            ("l_breast","r_breast","l_upper_leg_rear_helper","r_upper_leg_rear_helper")}}
        output.append(obj)
    bpy.ops.object.select_all(action="DESELECT")
    for o in output+[rig]:o.select_set(True)
    bpy.context.view_layer.objects.active=rig
    bpy.ops.export_scene.fbx(filepath=a.output,use_selection=True,add_leaf_bones=False,bake_anim=False,path_mode="AUTO",
        object_types={"MESH","ARMATURE"},use_armature_deform_only=False)
    with open(a.report,"w") as f:json.dump(summary,f,indent=2)
    print("Retargeted",len(output),"meshes; max joint error",fit)

if __name__=="__main__":
    main()
