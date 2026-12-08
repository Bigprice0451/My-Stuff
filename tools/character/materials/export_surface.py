"""Export the welded character surface in metres with each FBX polygon's UVs."""
import argparse
import sys
import bpy
import numpy as np

parser=argparse.ArgumentParser()
parser.add_argument("fbx")
parser.add_argument("output")
args=parser.parse_args(sys.argv[sys.argv.index("--")+1:])
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=args.fbx, use_custom_normals=False)
body=bpy.data.objects.get("Genesis9.Shape")
if body is None or body.type!="MESH":
    raise ValueError("Expected the welded Genesis 9 character mesh from the DAZ export")
mesh=body.data
mesh.calc_loop_triangles()
layer=mesh.uv_layers.active
if layer is None:
    raise ValueError("The DAZ export does not have an active UV layer")
materials=[m.name for m in mesh.materials]
positions=np.array([tuple(body.matrix_world@v.co) for v in mesh.vertices],dtype=np.float32)
indices=np.array([tuple(t.vertices) for t in mesh.loop_triangles],dtype=np.int32)
uv=np.array([[tuple(layer.data[i].uv) for i in t.loops] for t in mesh.loop_triangles],dtype=np.float32)
surfaces=np.array([t.material_index for t in mesh.loop_triangles],dtype=np.int16)
if not np.isfinite(positions).all() or not np.isfinite(uv).all():
    raise ValueError("Invalid position or UV coordinates in FBX")
np.savez_compressed(args.output,positions=positions,indices=indices,uv=uv,surfaces=surfaces,materials=materials)
