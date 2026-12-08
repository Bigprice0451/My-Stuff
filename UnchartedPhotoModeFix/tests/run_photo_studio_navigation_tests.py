"""Headless navigation tests using the pinned production ImGui revision.

The first run downloads eight upstream test-only source files into build/.
Their reviewed SHA-256 values are checked on every run; no game or OS input.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from urllib.request import urlopen

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--compiler', default='x86_64-w64-mingw32-clang++')
parser.add_argument('--equipment', action='store_true', help='Exercise the shared equipment checkbox controls instead')
parser.add_argument('--camera-switch', action='store_true', help='Exercise the camera switch controls and timer')
args = parser.parse_args()
deps = json.loads((root / 'tests/navigation-imgui-dependencies.json').read_text())
if deps['commit'] != (root / 'third_party/imgui/COMMIT.txt').read_text().strip():
    raise ValueError('Fixture and production ImGui revisions differ')
cache = root / 'build/navigation_imgui'
cache.mkdir(parents=True, exist_ok=True)
for name, expected in deps['files'].items():
    path = cache / name
    if not path.exists():
        data = urlopen(f"https://raw.githubusercontent.com/ocornut/imgui/{deps['commit']}/{name}", timeout=30).read()
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError(f'Unexpected upstream source: {name}')
        path.write_bytes(data)
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError(f'Fixture source changed: {name}')
name = 'camera_switch_tests' if args.camera_switch else 'waist_controls_tests' if args.equipment else 'photo_studio_navigation_tests'
exe = root / ('build/'+name+'.exe')
subprocess.run([args.compiler, '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-static',
    '-DIMGUI_ENABLE_TEST_ENGINE', '-DImTextureID=ImU64', '-I'+str(root/'third_party/imgui'), '-I'+str(cache),
    str(root/('tests/'+name+'.cpp')),
    *(str(cache/name) for name in deps['files'] if name.endswith('.cpp')), '-o', str(exe)], check=True)
subprocess.run([str(exe)], cwd=cache, check=True)
