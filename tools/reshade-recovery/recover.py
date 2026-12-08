"""Preserve a Git source tree in an unsigned ReShade add-on, or recover a legacy build."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path

import struct
import subprocess
import tempfile
import zipfile

RECORD = "reshade-source-v1.json"
GHIDRA = Path(r"D:\Tools\REA\providers\ghidra_12.1.4_PUBLIC")
DEFAULT_JDK = Path(r"D:\Tools\REA\providers\jdk-21.0.12.1+1")

def sha(data):
    return hashlib.sha256(data).hexdigest()

def inspect_pe(data):
    if data[:2] != b"MZ":
        raise ValueError("Expected a Windows PE add-on")
    pe = struct.unpack_from("<I", data, 60)[0]
    if data[pe:pe+4] != b"PE\0\0":
        raise ValueError("Invalid PE header")
    optional = pe + 24
    magic = struct.unpack_from("<H", data, optional)[0]
    if magic not in (0x10b, 0x20b):
        raise ValueError("Unknown PE optional header")
    directories = optional + (112 if magic == 0x20b else 96)
    return struct.unpack_from("<II", data, directories + 4*8)

def git(repo, *args):
    return subprocess.check_output(["git", "-C", str(repo), *args])

def pack(addon, repo, output):
    binary = addon.read_bytes()
    if any(inspect_pe(binary)):
        raise ValueError("Pack the unsigned build before applying an external signature.")
    if zipfile.is_zipfile(io.BytesIO(binary)):
        raise ValueError("This build already has a ZIP overlay. Select the original build.")
    if git(repo, "status", "--porcelain").strip():
        raise ValueError("Commit the source corresponding to the build first.")
    commit = git(repo, "rev-parse", "HEAD").decode().strip()
    tree = git(repo, "ls-tree", "-rz", commit).split(b"\0")
    archive_bytes = io.BytesIO()
    with zipfile.ZipFile(archive_bytes, "w", zipfile.ZIP_DEFLATED) as archive, subprocess.Popen(
            ["git","-C",str(repo),"cat-file","--batch"],stdin=subprocess.PIPE,stdout=subprocess.PIPE) as blobs:
        for record in filter(None, tree):
            properties, name = record.split(b"\t", 1)
            mode, kind, oid = properties.split()
            if kind != b"blob":
                raise ValueError("Vendor submodule sources or package their revisions separately.")
            entry = zipfile.ZipInfo(name.decode("utf-8"))
            entry.create_system = 3
            entry.external_attr = int(mode, 8) << 16
            entry.compress_type = zipfile.ZIP_DEFLATED
            blobs.stdin.write(oid+b"\n")
            blobs.stdin.flush()
            header = blobs.stdout.readline().split()
            if len(header)!=3 or header[:2]!=[oid,b"blob"]:
                raise ValueError("Git could not read source blob "+oid.decode("ascii"))
            content = blobs.stdout.read(int(header[2]))
            if len(content)!=int(header[2]) or blobs.stdout.read(1)!=b"\n":
                raise ValueError("Incomplete Git object")
            archive.writestr(entry,content)
        blobs.stdin.close()
    source = archive_bytes.getvalue()
    metadata = {"format":1, "commit":commit, "binary_size":len(binary),
                "binary_sha256":sha(binary), "source_sha256":sha(source)}
    with output.open("xb") as stream:
        try:
            stream.write(binary)
            with zipfile.ZipFile(stream,"w",allowZip64=False) as archive:
                archive.writestr(RECORD,json.dumps(metadata))
                archive.writestr("source.zip",source)
        except BaseException:
            stream.close()
            output.unlink(missing_ok=True)
            raise
    return metadata

def extract(addon, output):
    binary = addon.read_bytes()
    inspect_pe(binary)
    if not zipfile.is_zipfile(io.BytesIO(binary)):
        raise ValueError("No embedded source. Use the decompile command for an older add-on.")
    with zipfile.ZipFile(io.BytesIO(binary)) as archive:
        if sorted(archive.namelist()) != sorted([RECORD, "source.zip"]):
            raise ValueError("Unrecognized embedded archive")
        for entry in archive.infolist():
            if entry.file_size > 512*1024*1024:
                raise ValueError("Embedded source exceeds the size limit")
        metadata = json.loads(archive.read(RECORD))
        source = archive.read("source.zip")
        size = metadata["binary_size"]
        if (metadata["format"] != 1 or not 0 < size < len(binary) or
                sha(binary[:size]) != metadata["binary_sha256"] or sha(source) != metadata["source_sha256"]):
            raise ValueError("Embedded source or original binary failed its integrity check")
    # Return the byte-exact Git archive. No untrusted archive names become filesystem paths.
    with output.open("xb") as stream:
        stream.write(source)
    return metadata

def decompile(addon, output, ghidra):
    data = addon.read_bytes()
    inspect_pe(data)
    launcher = ghidra / "support/analyzeHeadless.bat"
    if not launcher.is_file():
        raise FileNotFoundError(launcher)
    output.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    if DEFAULT_JDK.is_dir():
        env["JAVA_HOME"] = str(DEFAULT_JDK)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        cmd = [str(launcher), temp, "recovery", "-import", str(addon.resolve()),
               "-scriptPath", str(Path(__file__).resolve().parent), "-postScript", "ExportSource.java",
               str(output.resolve()), "-deleteProject"]
        with (output/"analysis.log").open("w",encoding="utf8") as log:
            subprocess.run(cmd, check=True, stdout=log, stderr=subprocess.STDOUT, env=env)
    index=output/"functions.tsv"
    if not index.is_file() or index.stat().st_size<30:
        raise RuntimeError("Ghidra did not finish the export. Inspect analysis.log.")
    return {"binary_sha256":sha(data),"functions_index":str(index),"kind":"decompiled pseudocode"}

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    commands=parser.add_subparsers(dest="command",required=True)
    for name in ("pack","extract","decompile"):
        sub=commands.add_parser(name)
        sub.add_argument("addon",type=Path)
        if name=="pack": sub.add_argument("repo",type=Path)
        sub.add_argument("output",type=Path)
        if name=="decompile": sub.add_argument("--ghidra",type=Path,default=GHIDRA)
    args=parser.parse_args()
    if args.command=="pack": result=pack(args.addon,args.repo,args.output)
    elif args.command=="extract": result=extract(args.addon,args.output)
    else: result=decompile(args.addon,args.output,args.ghidra)
    print(json.dumps(result,indent=2))

if __name__=="__main__":
    main()


