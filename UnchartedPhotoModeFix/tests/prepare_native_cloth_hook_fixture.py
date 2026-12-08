"""Extract guarded native hook prologues for the isolated MinHook fixture."""
import hashlib
from pathlib import Path
import struct
import sys

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/"analysis-libs"))
sys.path.insert(0,str(ROOT/"PoseLibrary"))
import pefile
if len(sys.argv) == 2:
    GAME = Path(sys.argv[1])
    GAME_SHA256 = "d6aeafb1ad7ec428cc0b4849fd45b0dfb1349e00142b7911d63b407aa4c1a73a"
else:
    from read_native_pose_state import GAME, GAME_SHA256

with GAME.open("rb") as source:
    if hashlib.file_digest(source,"sha256").hexdigest()!=GAME_SHA256: raise ValueError("Unsupported executable")
pe=pefile.PE(str(GAME),fast_load=True)
targets=(0x1D3B720,0x1897030,0x1F3EED0,0x1F3F6E0,0x20B8290,0x1D3F630)
for after in (0x1D3B786,0x1F3EF39,0x1F3F286,0x1E5AC0D):
    raw=pe.get_data(after-5,5)
    if raw[0]!=0xE8 or after+struct.unpack_from("<i",raw,1)[0]!=0x1897030:
        raise ValueError("Native local timestep callsite changed")
lines=["#pragma once","#include <array>","#include <cstdint>",
       "// Build fixture only. Extracted from the hash-verified original executable.",
       "struct NativeClothHookBytes { std::uintptr_t rva; std::array<unsigned char,64> bytes; };",
       "inline constexpr std::array<NativeClothHookBytes,5> native_cloth_hooks{{"]
for rva in targets[:5]:
    lines.append("    {0x%X,{%s}},"%(rva,",".join("0x%02X"%b for b in pe.get_data(rva,64))))
lines += ["}};",""]
rva=targets[5]
lines.append("inline constexpr NativeClothHookBytes native_accessory_frame_hook{0x%X,{%s}};"%(rva,",".join("0x%02X"%b for b in pe.get_data(rva,64))))
output=ROOT/"UnchartedPhotoModeFix/build/native_cloth_hook_fixture.hpp"
output.write_text("\n".join(lines))
print("Exact six native prologues and four scoped timestep callsites verified.")
