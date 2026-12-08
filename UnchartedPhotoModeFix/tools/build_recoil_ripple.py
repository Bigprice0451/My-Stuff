"""Reduce the private Genesis 9 bounce and bilateral ripple to two skinning heights.

Run with Python and NumPy. The generated C++ table contains metres of movement
at the rear helpers. No source vertex positions, topology or per-vertex morphs
are copied. Clip 26 uses both sides at full strength, through all 15 shapes.
"""
import argparse
import gzip
import json
from pathlib import Path
from urllib.parse import unquote

import numpy as np


def document(path):
    raw = path.read_bytes()
    return json.loads(gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw)


def formula_values(formula, phase):
    # Sample the authored TCB curve. These presets specify zero tension,
    # continuity and bias. Use centered Hermite slopes between those keys.
    ops = formula["operations"]
    if ops[-1]["op"] != "spline_tcb":
        raise ValueError("Expected a TCB controller")
    keys = np.array([op["val"] for op in ops if isinstance(op.get("val"), list)])
    x, y = keys[:, 0], keys[:, 1]
    if np.any(keys[:, 2:]) or not np.all(np.diff(x) > 0):
        raise ValueError("Unsupported TCB parameters or knot ordering")
    slope = np.gradient(y, x)
    p = np.clip(phase, x[0], x[-1])
    i = np.clip(np.searchsorted(x, p, side="right") - 1, 0, len(x) - 2)
    width = x[i+1] - x[i]
    t = (p - x[i])/width
    return ((1+2*t)*(1-t)**2*y[i] + t*(1-t)**2*width*slope[i]
            + t*t*(3-2*t)*y[i+1] + t*t*(t-1)*width*slope[i+1])


def target(formula):
    return Path(unquote(formula["output"].split(".dsf#", 1)[0])).name


def compile_profile(root, genesis):
    paths = {p.stem:p for p in root.rglob("AC_G9_Glute_*.dsf")}
    def modifier(name):
        return document(paths["AC_G9_Glute_"+name])["modifier_library"][0]
    vertices = np.array(document(genesis)["geometry_library"][0]["vertices"]["values"])
    def vectors(morph):
        data = np.array(morph["morph"]["deltas"]["values"])
        if morph["morph"]["vertex_count"] != len(vertices):
            raise ValueError("Ripple pack and base geometry have different topology")
        return vertices[data[:,0].astype(int)], data[:,1:]

    time = np.linspace(0,.42,43)
    bounce = modifier("Animation_17_30Frames")["formulas"]
    lifts = []
    for row in bounce:
        if "Up_Down" in target(row):
            _, delta = vectors(document(paths[target(row)])["modifier_library"][0])
            power = np.sum(delta**2,axis=1)
            lifts.append(formula_values(row,time/.42)*np.average(delta[:,1],weights=power))
    if len(lifts)!=2:
        raise ValueError("Expected the two initial-bounce controls")

    cycle=modifier("Animation_26_30Frames")["formulas"][0]
    if target(cycle)!="AC_G9_Glute_Controller_01":
        raise ValueError("Expected the full-strength bilateral ripple")
    times=np.linspace(0,1,301)
    crest=times[np.argmax(formula_values(cycle,times))]
    # The authored return pass moves the concentration of displacement from
    # high to low. Let the initial bounce lead the wave by 30 milliseconds.
    progress=np.clip((time-.03)/.23,0,1)
    phase=formula_values(cycle,crest+(1-crest)*progress)
    upper,lower=np.zeros(len(time)),np.zeros(len(time))
    heights={}
    controls=modifier("Controller_01")["formulas"]
    for row in controls:
        name=target(row)
        pos,delta=vectors(document(paths[name])["modifier_library"][0])
        mag=np.sum(delta**2,axis=1)
        heights[name]=np.average(pos[:,1],weights=mag)
        weight=np.clip(formula_values(row,phase),0,1)
        # Average rearward displacement over broad upper and lower bands
        # in DAZ centimetres. A fixed width prevents a narrow peak dominating.
        for center,out in ((95.,upper),(81.,lower)):
            band=np.exp(-.5*((pos[:,1]-center)/3.)**2)
            out+=weight*np.average(np.maximum(0,-delta[:,2]),weights=band)
    if len(controls)!=15 or heights["AC_G9_Glute_Ripple_15"]-heights["AC_G9_Glute_Ripple_01"]<12:
        raise ValueError("The source ripple does not travel through the expected height range")
    envelope=np.clip((time-.03)/.025,0,1)*np.clip((.28-time)/.03,0,1)
    # Native trousers give the rear helper a fraction of the skin weight.
    # Convert cm to m and compensate within the bounded runtime displacement.
    profile=np.column_stack((np.mean(lifts,axis=0),upper*envelope,lower*envelope))*.04
    profile[[0,-1]]=0
    if not np.isfinite(profile).all() or np.max(abs(profile))>.12 or not (
        time[np.argmax(profile[:,1])] < time[np.argmax(profile[:,2])]):
        raise ValueError("Invalid recoil magnitude or propagation direction")
    return profile


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for arg in ("pack","genesis","output"):
        parser.add_argument(arg,type=Path)
    args=parser.parse_args()
    profile=compile_profile(args.pack,args.genesis)
    args.output.parent.mkdir(parents=True,exist_ok=True)
    tmp=args.output.with_suffix(".part")
    tmp.write_text("// Generated locally from AC Bounce clips 17 and 26.\n"
                   +"\n".join("{"+", ".join(f"{v:.8f}" for v in row)+"}," for row in profile)+"\n")
    tmp.replace(args.output)
    print("43 samples at 100 Hz. Upper/lower peak times (ms):",
          np.argmax(profile[:,1:],axis=0)*10,"peak movements (m):",np.max(abs(profile),axis=0))

