#pragma once

#include "native_photo_freeze.hpp"
#include <array>
#include <cstdint>
#include <limits>

namespace native_face
{
// Opcode 0x0F evaluates the facial program into processing+0x68, then frees
// processing+0x60 BEFORE hierarchy evaluation. Opcode 0x11 subsequently exports
// bank 2 (+0x68) to the public float cache. Observe that same private bank here;
// never fall back to a potentially older public cache or the freed input bank.
// The original archive's copy program must still map the first 27 floats 1:1.
inline bool capture_material_controls(std::uintptr_t processing,std::uintptr_t segment,
    const std::array<std::uint16_t,16> &fields,std::array<float,27> &out)
{
    if(fields[4]!=0 || fields[5]!=27 || fields[11]!=27 || fields[10]<27 || fields[10]>4096)return false;
    const std::size_t offset=segment+((fields[11]+3)/4)*16+fields[6];
    if(offset<segment || offset>std::numeric_limits<std::uintptr_t>::max()-27*4)return false;
    std::array<std::array<std::uint16_t,2>,27> program{};
    if(!native_photo::read(offset,program))return false;
    for(unsigned i=0;i<program.size();++i)
        if(program[i][0]!=i*4+1 || program[i][1]!=i*4+2)return false;
    std::uintptr_t bank=0;
    std::array<float,27> values{};
    if(!native_photo::read(processing+0x68,bank) || bank<0x10000 || (bank&15) ||
       !native_photo::read(bank,values))return false;
    out=values;return true;
}
}
