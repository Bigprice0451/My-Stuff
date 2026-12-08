"""Use Blender to export the welded, game-rigged skin as native vertex streams."""
import argparse
from collections import defaultdict
import itertools
import json
from pathlib import Path
import struct
import sys

import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree


def game_axes(vector):
    return vector.x, vector.z, -vector.y


def skin_weights(vertex, groups, joint_ids):
    pairs = [(joint_ids[groups[g.group].name], g.weight) for g in vertex.groups if g.weight > 0]
    if not 1 <= len(pairs) <= 8 or abs(sum(w for _, w in pairs)-1) > 1e-4:
        raise ValueError(f"Invalid weights for vertex {vertex.index}")
    limit = (1 << 22)-1
    quantized = [round(w * limit) for _, w in pairs]
    quantized[np.argmax(quantized)] += limit - sum(quantized)
    return b"".join(struct.pack("<I", (bone << 22) | n) for (bone, _), n in zip(pairs, quantized) if n)


def snorm(vector, w):
    return struct.pack("<4b", *(round(max(-1,min(1,x))*127) for x in game_axes(vector)), w)


def bake_vertex_occlusion(mesh):
    # Short, cosine-weighted rays capture creases on the neutral figure.
    # Long-range shadows are supplied by the game's lights.
    tree = BVHTree.FromPolygons([v.co for v in mesh.vertices],
                                [t.vertices[:] for t in mesh.loop_triangles], all_triangles=True)
    count = 48
    samples = []
    for i in range(count):
        radius = ((i+.5)/count)**.5
        angle = i*2.39996323
        samples.append(Vector((radius*np.cos(angle),radius*np.sin(angle),(1-radius*radius)**.5)))
    result = []
    for vertex in mesh.vertices:
        direction = vertex.normal.normalized()
        if direction.length < .5:
            result.append(1.)
            continue
        rotation = direction.to_track_quat("Z","Y")
        origin = vertex.co + direction*.0004
        darkness = 0.
        for sample in samples:
            distance = tree.ray_cast(origin, rotation @ sample, .035)[3]
            if distance is not None:
                darkness += (1-distance/.035)**2
        result.append(1-darkness/count)
    return np.asarray(result, dtype="f4")


def graft_uvs(body):
    mesh=body.data
    uv=mesh.uv_layers.active.data
    original=np.array([tuple(c.uv) for c in uv],dtype="f4")
    detail_uv={}
    skin=defaultdict(list)
    for poly in mesh.polygons:
        material=mesh.materials[poly.material_index].name
        if material.startswith("GP_"):skin[material].append(poly)
    max_gap=0.
    for shell_name in ("Minora","Majora"):
        coordinates=original.copy()
        obj=bpy.data.objects["GoldenPalace_G9_Shell_"+shell_name+".Shape"]
        shell=obj.data
        groups=defaultdict(list)
        for poly in shell.polygons:
            name=shell.materials[poly.material_index].name.split(".")[0]
            key=name.removeprefix("GoldenPalace_G9_9694_")
            if key in skin:groups[key].append(poly)
        for key,polys in skin.items():
            if len(polys)!=len(groups[key]):raise ValueError("Graft and shell topology disagree: "+key)
            for base,overlay in zip(polys,groups[key]):
                vertices=[body.matrix_world@mesh.vertices[i].co for i in base.vertices]
                other=[obj.matrix_world@shell.vertices[i].co for i in overlay.vertices]
                if len(vertices)!=len(other):raise ValueError("Different shell polygon size")
                # DAZ geoshells share the graft's topology. Handle a different
                # winding or first corner in FBX and validate physical distance.
                order=tuple(range(len(other)))
                gap=max((vertices[i]-other[j]).length for i,j in enumerate(order))
                if gap>.0002:
                    order=min(itertools.permutations(order),key=lambda row:sum((vertices[i]-other[j]).length_squared for i,j in enumerate(row)))
                    gap=max((vertices[i]-other[j]).length for i,j in enumerate(order))
                if gap>.012:raise ValueError(f"Unmatched {shell_name}/{key} shell corner ({gap:.4f} m)")
                max_gap=max(max_gap,gap)
                for base_loop,j in zip(base.loop_indices,order):
                    value=shell.uv_layers.active.data[overlay.loop_indices[j]].uv
                    coordinates[base_loop]=tuple(value)
                    if shell_name=="Minora":uv[base_loop].uv=value
        detail_uv[shell_name]=coordinates
    print("Verified both GP shell layouts; largest corner offset in metres",max_gap)
    return original,detail_uv


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("fbx", "joints", "bindings", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index("--")+1:])
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(args.fbx), use_custom_normals=False)
    obj = bpy.data.objects["Genesis9.Shape"]
    rig = obj.find_armature()
    if rig is None or sum(o.type == "ARMATURE" for o in bpy.data.objects) != 1:
        raise ValueError("The character must have one bound Lost Legacy skeleton")
    named = json.loads(args.joints.read_text())["names"]
    joint_ids = {name: index for index, name in enumerate(named)}
    used = {g.name for g in obj.vertex_groups}
    helpers = {"l_breast", "r_breast", "l_upper_leg_rear_helper", "r_upper_leg_rear_helper"}
    if not helpers <= used or not used <= set(named) or not used <= {b.name for b in rig.data.bones}:
        raise ValueError("The mesh and actor joint tables disagree")
    surfaces = set(json.loads(args.bindings.read_text())["surfaces"]) | {"Native Head"}
    mesh = obj.data
    original_uv,detail_uv=graft_uvs(obj)
    mesh.calc_loop_triangles()
    mesh.calc_tangents(uvmap=mesh.uv_layers.active.name)
    uv = mesh.uv_layers.active.data
    triangles = defaultdict(list)
    for tri in mesh.loop_triangles:
        material = mesh.materials[tri.material_index].name
        if material in surfaces:
            triangles[material].append(tuple(tri.loops))
    if set(triangles) != surfaces:
        raise ValueError("A skin surface is missing from the rigged FBX")
    args.output.mkdir(parents=True, exist_ok=True)
    np.save(args.output/"vertex-occlusion.npy", bake_vertex_occlusion(mesh))
    corner_ids=np.array([t.loops[:] for t in mesh.loop_triangles],dtype="i4")
    np.savez_compressed(args.output/"lighting-surface.npz",
        positions=np.array([tuple(obj.matrix_world@v.co) for v in mesh.vertices],dtype="f4"),
        indices=np.array([t.vertices[:] for t in mesh.loop_triangles],dtype="i4"),
        uv=np.array([tuple(c.uv) for c in uv],dtype="f4")[corner_ids],
        original_uv=original_uv[corner_ids],
        majora_uv=detail_uv["Majora"][corner_ids],
        minora_uv=detail_uv["Minora"][corner_ids],
        surfaces=np.array([t.material_index for t in mesh.loop_triangles],dtype="i2"),
        materials=np.array([m.name for m in mesh.materials]))
    transform = obj.matrix_world.to_3x3()
    normal_transform = transform.inverted().transposed()
    summary = {}
    for surface, faces in triangles.items():
        records = {}
        tile = np.floor(np.min([tuple(uv[i].uv) for face in faces for i in face], axis=0))
        arrays = {k:bytearray() for k in ("position","normal","bitangent","uv","indices","influences","weights")}
        for face in faces:
            for i in face:
                loop = mesh.loops[i]
                vertex = mesh.vertices[loop.vertex_index]
                normal = (normal_transform @ loop.normal).normalized()
                tangent = (transform @ loop.tangent).normalized()
                bitangent = normal.cross(tangent) * -loop.bitangent_sign
                n = snorm(normal, 0)
                b = snorm(bitangent, -127 if loop.bitangent_sign > 0 else 127)
                u, v = uv[i].uv
                tex = struct.pack("<2e", u-tile[0], 1-(v-tile[1]))
                key = (vertex.index, tex, n, b)
                if key not in records:
                    records[key] = len(records)
                    weights = skin_weights(vertex, obj.vertex_groups, joint_ids)
                    arrays["position"].extend(struct.pack("<3f", *game_axes(obj.matrix_world @ vertex.co)))
                    arrays["normal"].extend(n)
                    arrays["bitangent"].extend(b)
                    arrays["uv"].extend(tex)
                    arrays["influences"].extend(struct.pack("<II", len(weights)//4, len(arrays["weights"])))
                    arrays["weights"].extend(weights)
                arrays["indices"].extend(struct.pack("<H", records[key]))
        dest = args.output / (surface.replace(" ","_")+".npz")
        np.savez_compressed(dest, **{k:np.frombuffer(v,dtype="u1") for k,v in arrays.items()})
        summary[surface] = {"file":dest.name, "vertices":len(records), "indices":len(faces)*3}
    (args.output/"streams.json").write_text(json.dumps(summary, indent=2)+"\n")
    print("Verified skin on", len(used), "native joints across", len(triangles), "surfaces")


if __name__ == "__main__":
    main()
