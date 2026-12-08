#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <cstdint>
#include <cstddef>
#include <array>
#include <cstring>

namespace native_photo
{
template<class T> inline bool read(std::uintptr_t address,T &out)
{
    SIZE_T copied=0;
    return address>=0x10000 && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(address),
        &out,sizeof(out),&copied) && copied==sizeof(out);
}

enum class FreezeFailureCode : std::uint8_t
{
    none, active_read, inactive, manager_read, alias_read, manager_mismatch,
    vtable_read, vtable_mismatch, clock_read, delta, ticks, pauses
};
struct FreezeFailure
{
    FreezeFailureCode code=FreezeFailureCode::none;
    std::uint8_t clock=255,active=0;
    std::uintptr_t manager=0,alias=0,vtable=0;
    float delta=0;
    std::int64_t ticks=0;
    std::int16_t pauses=0;
};

// This guard describes actual frozen simulation, including the entry frame.
// A pause count alone is insufficient until both delta fields are exact zero.
// Optional diagnostics describe the actual failed read/check, without another
// read after the failure. The ordinary caller performs the same bounded reads.
inline bool strictly_frozen(std::uintptr_t base,FreezeFailure *failure)
{
    std::uint8_t active=0;
    std::uintptr_t manager=0,alias=0,vtable=0;
    const auto fail=[&](FreezeFailureCode code)
    {
        if(failure)*failure={code,255,active,manager,alias,vtable};
        return false;
    };
    if(!read(base+0x3EC258C,active))return fail(FreezeFailureCode::active_read);
    if(active!=1)return fail(FreezeFailureCode::inactive);
    if(!read(base+0x37E0250,manager))return fail(FreezeFailureCode::manager_read);
    if(!read(base+0x3FE1088,alias))return fail(FreezeFailureCode::alias_read);
    if(manager!=alias)return fail(FreezeFailureCode::manager_mismatch);
    if(!read(manager,vtable))return fail(FreezeFailureCode::vtable_read);
    if(vtable!=base+0x28FB968)return fail(FreezeFailureCode::vtable_mismatch);
    for(std::size_t index=0;index<3;++index)
    {
        float delta=1;
        std::int64_t ticks=1;
        std::int16_t pauses=0;
        const auto clock=manager+index*0x70;
        // These three fields belong to one native clock object. One bounded
        // read keeps every original validation while avoiding three kernel
        // round trips in every animation consumer. Padding is never inspected.
        std::array<std::byte,0x22> state{};
        if(!read(clock+0x80,state))
        {
            fail(FreezeFailureCode::clock_read);
            if(failure)failure->clock=static_cast<std::uint8_t>(index);
            return false;
        }
        std::memcpy(&delta,state.data(),sizeof(delta));
        std::memcpy(&ticks,state.data()+8,sizeof(ticks));
        std::memcpy(&pauses,state.data()+0x20,sizeof(pauses));
        const auto code=delta!=0.0f ? FreezeFailureCode::delta : ticks!=0 ? FreezeFailureCode::ticks :
            pauses<=0 ? FreezeFailureCode::pauses : FreezeFailureCode::none;
        if(code!=FreezeFailureCode::none)
        {
            if(failure)*failure={code,static_cast<std::uint8_t>(index),active,manager,alias,vtable,delta,ticks,pauses};
            return false;
        }
    }
    if(failure)*failure={};
    return true;
}
inline bool strictly_frozen(std::uintptr_t base){return strictly_frozen(base,nullptr);}
}
