"""Rebuild the Lost Legacy actor77 archive with the user's private Chloe PAKs."""
import argparse
from dataclasses import dataclass
import hashlib
from pathlib import Path
import struct


HEADER = struct.Struct(">4sI4s5I")
BLOCK = 65536
MEMBERS = ("chloe.pak", "chloe-head.pak")


@dataclass(frozen=True)
class Member:
    identity: bytes
    block_index: int
    size: int
    offset: int
    lengths: bytes
    stored_size: int


def directory(path):
    with path.open("rb") as f:
        magic, version, codec, toc, row, count, block, flags = HEADER.unpack(f.read(32))
        if (magic,version,codec,row,block,flags)!=(b"PSAR",65540,b"oodl",30,BLOCK,0):
            raise ValueError("Expected a retail Lost Legacy PC actor archive")
        if not (0<count<100000 and 32+count*row<=toc<=32*1024*1024):
            raise ValueError("Invalid archive directory length")
        data=f.read(toc-32)
        if len(data)!=toc-32:
            raise ValueError("Truncated archive directory")
        sizes=data[count*row:]
        entries=[]
        next_offset=toc
        next_block=0
        for i in range(count):
            entry=data[i*row:(i+1)*row]
            index=int.from_bytes(entry[16:20],"big")
            size=int.from_bytes(entry[20:25],"big")
            offset=int.from_bytes(entry[25:30],"big")
            blocks=(size+block-1)//block
            lengths=sizes[index*2:(index+blocks)*2]
            if index!=next_block or offset!=next_offset or len(lengths)!=blocks*2:
                raise ValueError("Unsupported actor archive block layout")
            stored=sum(length or BLOCK for (length,) in struct.iter_unpack(">H",lengths))
            entries.append(Member(entry[:16],index,size,offset,lengths,stored))
            next_offset+=stored
            next_block+=blocks
        if next_offset!=path.stat().st_size or next_block*2!=len(sizes):
            raise ValueError("Archive extents exceed the file")
        return entries


def transfer(source, size, *, target=None):
    digest=hashlib.sha256()
    while size:
        part=source.read(min(size,1024*1024))
        if not part:
            raise ValueError("Unexpected end of archive")
        if target is not None:
            target.write(part)
        digest.update(part)
        size-=len(part)
    return digest.digest()


def build(original, folder, output):
    if original.resolve()==output.resolve():
        raise ValueError("Build into a separate output file")
    entries=directory(original)
    replacements={hashlib.md5(n.encode()).digest():folder/n for n in MEMBERS}
    if sum(e.identity in replacements for e in entries)!=len(MEMBERS):
        raise ValueError("The archive lacks the expected Chloe body/head pair")
    records=[]
    lengths=bytearray()
    for e in entries:
        target=replacements.get(e.identity)
        if target:
            with target.open("rb") as f:
                if f.read(4)!=struct.pack("<I",2681):
                    raise ValueError("Expected a native Chloe PAK at "+str(target))
            size=target.stat().st_size
            full,last=divmod(size,BLOCK)
            chunks=bytes(2*full)+(struct.pack(">H",last) if last else b"")
            stored=size
        else:
            size,stored,chunks=e.size,e.stored_size,e.lengths
        records.append((len(lengths)//2,size,stored))
        lengths.extend(chunks)
    toc=32+len(entries)*30+len(lengths)
    stage=output.with_suffix(output.suffix+".building")
    output.parent.mkdir(parents=True,exist_ok=True)
    try:
        with original.open("rb") as src, stage.open("xb") as dst:
            dst.write(HEADER.pack(b"PSAR",65540,b"oodl",toc,30,len(entries),BLOCK,0))
            at=toc
            for e,(index,size,stored) in zip(entries,records):
                dst.write(e.identity+struct.pack(">I",index)+size.to_bytes(5,"big")+at.to_bytes(5,"big"))
                at+=stored
            dst.write(lengths)
            expected=[]
            for entry in entries:
                if entry.identity in replacements:
                    source=replacements[entry.identity]
                    with source.open("rb") as body:
                        expected.append(transfer(body,source.stat().st_size,target=dst))
                else:
                    src.seek(entry.offset)
                    expected.append(transfer(src,entry.stored_size,target=dst))
        rebuilt=directory(stage)
        with stage.open("rb") as check:
            for old,new,digest in zip(entries,rebuilt,expected):
                if (old.identity!=new.identity or
                    (old.identity not in replacements and (old.size,old.lengths)!=(new.size,new.lengths))):
                    raise ValueError("Unrelated member changed in the rebuilt archive")
                check.seek(new.offset)
                if transfer(check,new.stored_size)!=digest:
                    raise ValueError("Stored member data failed verification")
        stage.replace(output)
    finally:
        # Only clean up a stage this invocation actually opened.
        if "dst" in locals():
            stage.unlink(missing_ok=True)
    print(f"Verified {len(entries)-2} untouched archive members and both private Chloe PAKs.")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original",type=Path)
    parser.add_argument("private_paks",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    build(args.original,args.private_paks,args.output)
