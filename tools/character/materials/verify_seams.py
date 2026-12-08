from pathlib import Path
import json,hashlib
from PIL import Image
import numpy as np
root=Path.cwd()
def image_sample(texture,uv):
    with Image.open(texture) as image: a=np.asarray(image.convert("L"),dtype=np.float64)
    h,w=a.shape
    p=np.clip(uv*np.array([w,-h])+[-.5,h-.5],[0,0],[w-1,h-1])
    i=p.astype(int);d=p-i;x,y=i.T;fx,fy=d.T
    right,down=np.minimum(x+1,w-1),np.minimum(y+1,h-1)
    return (1-fx)*(1-fy)*a[y,x]+fx*(1-fy)*a[y,right]+(1-fx)*fy*a[down,x]+fx*fy*a[down,right]

def verify(surface,face,cache,output):
    src=json.loads(face.read_text())
    manifest=json.loads((output/"body-mask-bindings.json").read_text())
    with np.load(surface) as data:
        pos,ind,uv,mat,names=(data[k] for k in ("positions","indices","uv","surfaces","materials"))
    results={}
    for slot in ("g_tNdFetchCWetnessMask04Map","g_tNdFetchMudMask04Map","g_tNdFetchDirtMask04Map"):
        values={}
        for name in ("Native Head","Skin Transition","Body","Legs","Arms","G9 Head"):
            mask=mat==names.tolist().index(name)
            capture=uv[mask].reshape(-1,2)
            capture=capture-np.floor(capture.min(0))
            if name=="Native Head":im=cache/(src["textures"][slot]["hash"]+".png")
            else:
                entry=manifest["surfaces"][name]["maps"][slot]
                im=output/entry['dds']
                if hashlib.sha256(im.read_bytes()).hexdigest()!=entry["dds_sha256"]:raise ValueError(f"Changed mask: {im}")
            corners={}
            for key,value in zip(map(tuple,pos[ind[mask].ravel()].round(5)),image_sample(im,capture)):
                if key in corners:
                    lo,hi=corners[key]
                    corners[key]=(min(lo,value),max(hi,value))
                else:
                    corners[key]=(value,value)
            values[name]=corners
        pairs={}
        for a,b in (("Native Head","Skin Transition"),("Skin Transition","G9 Head"),("G9 Head","Body"),("Body","Legs"),("Body","Arms")):
            common=values[a].keys()&values[b].keys()
            if not common:raise ValueError(f"No verified boundary between {a} and {b}")
            error=[max(abs(values[a][k][0]-values[b][k][1]),abs(values[a][k][1]-values[b][k][0])) for k in common]
            pairs[a+" / "+b]={"vertices":len(common),"median":round(float(np.median(error)),2),
                    "p95":round(float(np.quantile(error,.95)),2),"max":round(max(error),2)}
        results[slot]=pairs
    return results

if __name__=="__main__":
    import argparse
    p=argparse.ArgumentParser(description="Compare decoded BC4 weather masks at corresponding skin boundary vertices.")
    for a in ("surface","face","textures","compiled","report"):p.add_argument(a,type=Path)
    a=p.parse_args()
    data=verify(a.surface,a.face,a.textures,a.compiled)
    a.report.write_text(json.dumps(data,indent=2)+"\n")
    print(json.dumps(data,indent=2))
