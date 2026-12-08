#pragma once
#include <Windows.h>
#include <MinHook.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "native_shadow_range.generated.hpp"
extern "C" volatile LONG native_shadow_resolution_enabled;

namespace native_shadow_range {
// The builder publishes near + N split distances. All projection, caster
// frustum and shader-constant consumers use these frame-owned outputs later.
// Keep far coverage/count fixed. Widen internal ranges by at most 25%, using
// no more than half the next interval; malformed or inactive data stays native.
inline bool extend(std::uint64_t count,float *distances) noexcept {
    if(!distances || count<2 || count>4)return false;
    for(unsigned i=0;i<=count;++i)
        if(!std::isfinite(distances[i]) || distances[i]<0 || (i&&distances[i]<=distances[i-1]))return false;
    std::array<float,5> original{};std::copy_n(distances,count+1,original.data());
    for(unsigned i=1;i<count;++i)
        distances[i]=std::min(original[i]*1.25f,original[i]+(original[i+1]-original[i])*0.5f);
    return true;
}
using Builder=void (*)(void *,void *,std::uint64_t *,float *);
inline Builder original=nullptr;
inline bool installed=false;
inline void hooked(void *context,void *scene,std::uint64_t *count,float *distances) {
    // The native early return for an absent camera leaves old output intact.
    // Never expand those stale values again during loading/scene teardown.
    // These are the same two caller-owned pointers the guarded leaf reads.
    void *owner=nullptr,*camera=nullptr;
    std::memcpy(&owner,static_cast<char *>(scene)+0x18,sizeof(owner));
    std::memcpy(&camera,static_cast<char *>(owner)+0x28,sizeof(camera));
    original(context,scene,count,distances);
    if(camera && native_shadow_resolution_enabled && count)extend(*count,distances);
}
inline bool install(std::uintptr_t base,bool verified_u4) {
    if(!verified_u4 || !base || installed || original)return false;
    std::array<std::uint8_t,sizeof(binary::builder)> actual{};SIZE_T read=0;
    auto *target=reinterpret_cast<void *>(base+binary::builder_rva);
    if(!ReadProcessMemory(GetCurrentProcess(),target,actual.data(),actual.size(),&read)||
       read!=actual.size()||std::memcmp(actual.data(),binary::builder,actual.size()))return false;
    auto initialized=MH_Initialize();if(initialized!=MH_OK&&initialized!=MH_ERROR_ALREADY_INITIALIZED)return false;
    if(MH_CreateHook(target,reinterpret_cast<void *>(&hooked),reinterpret_cast<void **>(&original))!=MH_OK)return false;
    HMODULE pinned=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&hooked),&pinned)||MH_EnableHook(target)!=MH_OK) {
        MH_RemoveHook(target);original=nullptr;return false;
    }
    installed=true;return true;
}
}
