"""Run the byte-preservation and corruption checks against any unsigned test add-on."""
import argparse
import subprocess
import tempfile
import zipfile
from pathlib import Path
from recover import pack, extract

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("addon",type=Path)
    parser.add_argument("scratch",type=Path)
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(dir=args.scratch) as tmp:
        work=Path(tmp)
        repo=work/"source"
        subprocess.run(["git","init","-q",str(repo)],check=True)
        (repo/"shader.fx").write_bytes(b"// original source\r\n")
        git=["git","-C",str(repo)]
        subprocess.run(git+["add","shader.fx"],check=True)
        subprocess.run(git+["-c","user.name=Test","-c","user.email=test@localhost","commit","-qm","test"],check=True)
        build=work/"test.addon64"
        metadata=pack(args.addon,repo,build)
        assert extract(build,work/"sources.zip")==metadata
        with zipfile.ZipFile(work/"sources.zip") as archive:
            assert archive.read("shader.fx")==subprocess.check_output(git+["show","HEAD:shader.fx"])
        corrupted=bytearray(build.read_bytes())
        corrupted[50]^=1
        build.write_bytes(corrupted)
        try:
            extract(build,work/"corrupt.zip")
        except ValueError:
            pass
        else:
            raise ValueError("Corrupted module passed")
        print("Source matches the Git blob. Corrupted module rejected.")
if __name__ == "__main__":
    main()
