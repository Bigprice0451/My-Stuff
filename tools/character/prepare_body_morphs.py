"""Prepare Chloe's body proportions in a separate DUF for DAZ Studio 4.24."""
import argparse
from copy import deepcopy
import gzip
import json
from pathlib import Path
from urllib.parse import unquote


BODY = ("body_bs_MassBody", "body_bs_GluteCrease", "body_bs_GluteDepthLower", "body_bs_GluteDepthUpper")


def load_scene(path):
    raw = path.read_bytes()
    return json.loads(gzip.decompress(raw) if raw.startswith(b"\x1f\x8b") else raw)


def selected(scene):
    return {row["id"]: row for row in scene["scene"]["modifiers"]
            if row.get("parent") == "#Genesis9-1" and row["id"] in BODY}


def prepare(chloe, lila, library, output, breasts_small=0.15):
    if not 0 <= breasts_small <= 1:
        raise ValueError("Breasts Small must be a dial value from 0 to 1")
    scene, donor = load_scene(chloe), selected(load_scene(lila))
    existing = selected(scene)
    if set(donor) != set(BODY):
        raise ValueError("The saved Lila scene does not contain all four body controls")
    values = {}
    for name in BODY:
        record = deepcopy(donor[name])
        target = "/data/Daz%203D/Genesis%209/Base/Morphs/" + record["url"].split("/Morphs/", 1)[1]
        asset, fragment = unquote(target).split("#")
        definitions = load_scene(library / asset.lstrip("/"))["modifier_library"]
        if not any(mod["id"] == fragment for mod in definitions):
            raise ValueError("Missing target morph definition for " + name)
        record["url"] = target
        values[name] = record["channel"]["current_value"]
        if name in existing:
            existing[name]["channel"]["current_value"] = values[name]
        else:
            scene["scene"]["modifiers"].append(record)
    # Use the Genesis 9 shape controller, so DAZ evaluates auto-follow and
    # correctives before the mesh is welded and bound to the game skeleton.
    small_ref="/data/Daz%203D/Genesis%209/Base/Morphs/Daz%203D/Body%20Feminine/body_bs_BreastsSmall.dsf"
    small=load_scene(library/unquote(small_ref).lstrip("/"))["modifier_library"][0]
    if small["channel"]["label"]!="Breasts Small" or not small["channel"].get("display_as_percent"):
        raise ValueError("Expected the Genesis 9 Breasts Small percentage dial")
    small_url=small_ref+"#"+small["id"]
    row=next((m for m in scene["scene"]["modifiers"] if m.get("url")==small_url and m.get("parent")=="#Genesis9-1"),None)
    if row is None:
        row={"id":"body_bs_BreastsSmall","url":small_url,"parent":"#Genesis9-1",
             "channel":{"id":"value","type":"float","name":"Value"}}
        scene["scene"]["modifiers"].append(row)
    row["channel"]["current_value"]=breasts_small
    # Exclusive creation protects the user's source scenes, including when an
    # output path resolves through a link. Generate all data before opening it.
    payload=gzip.compress(json.dumps(scene,ensure_ascii=True).encode(),compresslevel=2,mtime=0)
    with output.open("xb") as stream:
        try:
            stream.write(payload)
        except OSError:
            stream.close()
            output.unlink()
            raise
    return values,small_url


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("chloe","lila","library","output"):
        parser.add_argument(name,type=Path)
    parser.add_argument("--breasts-small",type=float,default=0.15)
    args=parser.parse_args()
    prepare(args.chloe,args.lila,args.library,args.output,args.breasts_small)
