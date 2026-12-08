"""Read the retail Lost Legacy GEOMETRY_1 material tables and resolved texture IDs."""
import argparse
import hashlib
import json
import struct
from pathlib import Path

class Pak:
    def __init__(self, path):
        self.data=path.read_bytes()
        magic,_,_,_,count,table,_,fixups=self.unpack("<8I",0)
        if magic not in (2681,68217,2147486329) or not 0<count<16384:
            raise ValueError("Expected a Legacy of Thieves Collection PC asset")
        self.pages=[self.unpack("<3I",table+12*i)[:2] for i in range(count)]
        _,entries,num=self.unpack("<3I",fixups)
        self.links={}
        for i in range(num):
            source,target,offset=self.unpack("<HHI",entries+i*8)
            start,length=self.pages[source]
            if offset+8>length or target>=count: raise ValueError("Invalid PAK relocation")
            self.links[start+offset]=target

    def unpack(self,fmt,at):
        return struct.unpack_from(fmt,self.data,at)

    def pointer(self,at):
        value,=self.unpack("<Q",at)
        if at not in self.links:
            if value==0: return 0
            raise ValueError(f"Missing resource link at {at:#x}")
        start,length=self.pages[self.links[at]]
        if value>=length: raise ValueError("Invalid target within resource page")
        return start+value

    def string(self,at):
        end=self.data.index(b"\0",at,min(at+4096,len(self.data)))
        return self.data[at:end].decode("utf8")

    def geometry(self):
        for start,size in self.pages:
            count,=self.unpack("<H",start+18)
            for i in range(count):
                location,=self.unpack("<I",start+20+i*16+8)
                type_rel,=self.unpack("<Q",start+location+8)
                if self.string(start+type_rel)=="GEOMETRY_1": return start+location+32
        raise ValueError("No geometry resource in this PAK")

    def material(self,addr):
        string_ptr=lambda at:self.string(self.pointer(at))
        params,slots=self.pointer(addr+32),self.pointer(addr+40)
        nparams,nslots=self.unpack("<II",addr+60)
        if nslots>256 or nparams>256:raise ValueError("Invalid material table counts")
        tex={}
        for i in range(nslots):
            desc=slots+i*40
            ref=self.pointer(desc+16)
            path=self.string(self.pointer(ref))
            name=string_ptr(desc)
            tex[name]={"asset":path,"hash":str(self.unpack("<Q",ref+8)[0])}
        values={}
        for i in range(nparams):
            param=params+24*i
            n,=self.unpack("<I",param+16)
            if n>4: raise ValueError("Expected a scalar or vector")
            values[string_ptr(param)]=self.unpack("<"+"f"*n,self.pointer(param+8))
        return {"name":string_ptr(addr),"shader":string_ptr(addr+8),"textures":tex,"parameters":values}

    def find_material(self,wanted):
        geo=self.geometry()
        version,_,count=self.unpack("<III",geo)
        if version!=30 or not 0<count<=256:raise ValueError("Unknown geometry descriptor")
        meshes=self.pointer(geo+40)
        seen=set()
        for index in range(count):
            mat=self.pointer(meshes+index*176+80)
            if mat in seen:continue
            seen.add(mat)
            name=self.string(self.pointer(mat))
            if name.split(":")[0].split("/")[-1]==wanted:return self.material(mat)
        raise ValueError("Material not found: "+wanted)

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pak",type=Path)
    parser.add_argument("material")
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    pak=Pak(args.pak)
    data=pak.find_material(args.material)
    data["source_sha256"]=hashlib.sha256(pak.data).hexdigest()
    args.output.write_text(json.dumps(data,indent=2)+"\n")
