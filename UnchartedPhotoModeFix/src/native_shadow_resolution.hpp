#pragma once
#include <Windows.h>
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include "supported_game.hpp"

extern "C" {
extern volatile LONG native_shadow_resolution_enabled;
extern volatile LONG native_character_shadows_enabled;
extern void *native_shadow_resolution_original;
extern void *native_character_shadow_originals[3];
extern void *native_shadow_culling_originals[3];
extern void *native_shadow_culling_continuations[3];
void native_shadow_resolution_hook();
void native_shadow_culling_hook_0();
void native_shadow_culling_hook_1();
void native_shadow_culling_hook_2();
void native_character_shadow_size_hook();
void native_uncharted4_shadow_size_hook();
void native_character_shadow_budget_hook();
void native_uncharted4_shadow_budget_hook();
void native_character_shadow_ambient_hook();
}

namespace native_shadow_resolution {
class Runtime {
public:
    struct Guard {std::uintptr_t rva;std::array<std::uint8_t,32> bytes;std::size_t size;};
    struct Layout {
        std::uintptr_t site;
        std::array<std::uintptr_t,3> casters;
        std::size_t caster_count;
        std::array<std::uintptr_t,3> characters;
        const Guard *guards;
        std::size_t guard_count;
    };
    // Retained names are the Lost Legacy fixture contract used by the native
    // assembly tests. Runtime installation selects an explicit game layout.
    static constexpr std::uintptr_t site_rva=0x16648D3;
    inline static constexpr std::array<std::uintptr_t,3> caster_sites{0x1887878,0x1A2E242,0x1AEB470};
    // Ultra sunlight request, shared shadow allocator budget, and frame-owned
    // ambient resolution publication. All consumers see one coherent mode.
    inline static constexpr std::array<std::uintptr_t,3> character_sites{0x1664992,0x1664E59,0x149C9A};
    inline static constexpr Guard guards[]={
        {0x1664893,{0x8B,0x05,0x4B,0x64,0x02,0x05,0xC5,0xF8,0x57,0xC0,0xC5,0xFA,0x2A,0x82,0xDC,0x02,0,0},18},
        {0x16648BD,{0xC4,0xE1,0xE2,0x2A,0xD8,0xC5,0xF8,0x57,0xC0,0xC5,0xEA,0x5F,0xC8,0xC5,0xF2,0x5D,0xD3},17},
        {0x16648CE,{0xC4,0xE1,0xFA,0x2C,0xC2,0x85,0xC0,0x74,0x17,0x8B,0xC0},11},
        {0x1664992,{0xB8,0,0x10,0,0,0x3B,0xC8,0xC5,0xF8,0x57,0xC0,0x0F,0x42,0xC1,0x44,0x8B,0xF8},17},
        {0x1664E56,{0x0F,0x4D,0xC8,0x47,0x8D,0x0C,0x14,0x48,0x89,0x4D,0x90,0x43,0x8D,0x14,0x19},15},
        {0x1887871,{0x49,0x8B,0x87,0x20,0x09,0x01,0,0x80,0xB8,0xD4,0x02,0,0,0,0x0F,0x84,0xDD,0,0,0},20},
        {0x1A2E23B,{0x48,0x8B,0x83,0x20,0x09,0x01,0,0x80,0xB8,0xD4,0x02,0,0,0,0x0F,0x84,0x8B,0,0,0},20},
        {0x1AEB469,{0x48,0x8B,0x8A,0x20,0x09,0x01,0,0x80,0xB9,0xD4,0x02,0,0,0,0x0F,0x84,0x6A,0x01,0,0},20},
        {0x149C95,{0xC4,0xE1,0xFA,0x2C,0xC0,0x41,0x89,0x86,0x1C,0x15,0x01,0},12},
        {0x1664831,{0x85,0xC9,0x74,0x37,0x49,0x8B,0x86,0x28,0x09,0x01,0,0x83,0xB8,0x58,0x01,0,0,0x02,0x74,0x27},20},
        {0x1664E4B,{0x83,0x7D,0x0C,0x03,0x44,0x89,0xA5,0xC8,0,0,0,0x0F,0x4D,0xC8},14}
    };
    inline static constexpr Guard u4_guards[]={
        {0x15790D8,{0x8B,0x05,0x9E,0x65,0xF6,0x04,0xC5,0xF8,0x57,0xC0,0xC5,0xFA,0x2A,0x82,0x88,0x02,0,0},18},
        {0x1579102,{0xC4,0xE1,0xE2,0x2A,0xD8,0xC5,0xF8,0x57,0xC0,0xC5,0xEA,0x5F,0xC8,0xC5,0xF2,0x5D,0xD3},17},
        {0x1579113,{0xC4,0xE1,0xFA,0x2C,0xC2,0x85,0xC0,0x74,0x17,0x8B,0xC0},11},
        {0x15791D4,{0xB8,0,0x10,0,0,0x3B,0xC8,0xC5,0xF8,0x57,0xC0,0x0F,0x42,0xC1,0x44,0x8B,0xF0},17},
        {0x157967C,{0x0F,0x4D,0xC8,0x45,0x8D,0x0C,0x1C,0x48,0x89,0x4D,0x98,0x43,0x8D,0x14,0x11},15},
        {0x13FFD8,{0xC4,0xE1,0xFA,0x2C,0xC0,0x41,0x89,0x86,0xBC,0x14,0x01,0},12},
        {0x1579076,{0x85,0xC9,0x74,0x37,0x49,0x8B,0x87,0xC8,0x08,0x01,0,0x83,0xB8,0x58,0x01,0,0,0x02,0x74,0x27},20},
        {0x1579671,{0x83,0x7D,0xE8,0x03,0x44,0x89,0xA5,0xB0,0,0,0,0x0F,0x4D,0xC8},14},
        // U4 compares against the previous pool chunk before its tier budget.
        // Validate both its live register and the spill used by later passes.
        {0x157963E,{0x44,0x8B,0x05,0x17,0xC7,0xF3,0x01},7},
        {0x1579666,{0x44,0x89,0x45,0xA8},4},
        {0x157968B,{0x41,0x3B,0xD0,0x77,0x0B,0x8B,0xC2,0x48,0x3B,0xC1},10},
        // The native builder grows its own pool from the final descriptors.
        {0x1952934,{0x4D,0x8B,0xC4,0x49,0x8B,0xD4,0xE8,0x21,0xEA,0xCA,0xFF},11}
    };
    static constexpr Layout lost_legacy_layout() {
        return {site_rva,caster_sites,3,character_sites,guards,std::size(guards)};
    }
    static constexpr Layout uncharted4_layout() {
        // Only these U4 publication sites have been mapped and guarded. Do not
        // infer a U4 caster-distance bypass from the Lost Legacy addresses.
        return {0x1579118,{0,0,0},0,{0x15791D4,0x157967F,0x13FFDD},u4_guards,std::size(u4_guards)};
    }
    bool install(std::uintptr_t base,bool host_hash_verified,
                 supported_game::Target target=supported_game::Target::lost_legacy) {
        if(!base||!host_hash_verified||ready()||installed_)return false;
        const auto layout=target==supported_game::Target::uncharted4?uncharted4_layout():lost_legacy_layout();
        for(std::size_t index=0;index<layout.guard_count;++index) {
            const auto &guard=layout.guards[index];
            std::array<std::uint8_t,32> actual{};SIZE_T copied=0;
            if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(base+guard.rva),actual.data(),guard.size,&copied)||
                copied!=guard.size||std::memcmp(actual.data(),guard.bytes.data(),guard.size))return false;
        }
        const auto initialized=MH_Initialize();
        if(initialized!=MH_OK&&initialized!=MH_ERROR_ALREADY_INITIALIZED)return false;
        std::array<void *,7> sites{},callbacks{};
        std::array<void **,7> originals{};
        std::size_t count=0;
        sites[count]=reinterpret_cast<void *>(base+layout.site);
        callbacks[count]=reinterpret_cast<void *>(&native_shadow_resolution_hook);
        originals[count++]=&native_shadow_resolution_original;
        void *caster_callbacks[]{reinterpret_cast<void *>(&native_shadow_culling_hook_0),
            reinterpret_cast<void *>(&native_shadow_culling_hook_1),reinterpret_cast<void *>(&native_shadow_culling_hook_2)};
        for(std::size_t index=0;index<layout.caster_count;++index) {
            sites[count]=reinterpret_cast<void *>(base+layout.casters[index]);
            callbacks[count]=caster_callbacks[index];originals[count++]=&native_shadow_culling_originals[index];
        }
        void *character_callbacks[]{target==supported_game::Target::uncharted4?
                reinterpret_cast<void *>(&native_uncharted4_shadow_size_hook):reinterpret_cast<void *>(&native_character_shadow_size_hook),
            target==supported_game::Target::uncharted4?
                reinterpret_cast<void *>(&native_uncharted4_shadow_budget_hook):
                reinterpret_cast<void *>(&native_character_shadow_budget_hook),
            reinterpret_cast<void *>(&native_character_shadow_ambient_hook)};
        for(std::size_t index=0;index<3;++index) {
            sites[count]=reinterpret_cast<void *>(base+layout.characters[index]);
            callbacks[count]=character_callbacks[index];originals[count++]=&native_character_shadow_originals[index];
        }
        unsigned created=0;
        for(;created<count;++created)if(MH_CreateHook(sites[created],callbacks[created],originals[created])!=MH_OK)break;
        if(created!=count){for(unsigned i=0;i<created;++i)MH_RemoveHook(sites[i]);return false;}
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&native_shadow_resolution_hook),&pinned)) {
            for(std::size_t index=0;index<count;++index)MH_RemoveHook(sites[index]);return false;
        }
        for(std::size_t i=0;i<layout.caster_count;++i)
            native_shadow_culling_continuations[i]=reinterpret_cast<void *>(base+layout.casters[i]+7);
        unsigned enabled=0;
        for(;enabled<count;++enabled)if(MH_EnableHook(sites[enabled])!=MH_OK)break;
        if(enabled!=count) {
            for(unsigned i=0;i<enabled;++i)MH_DisableHook(sites[i]);
            for(std::size_t index=0;index<count;++index)MH_RemoveHook(sites[index]);return false;
        }
        installed_=true;ready_.store(true,std::memory_order_release);
        request(requested());request_character(character_requested());return true;
    }
    void request(bool value) {
        requested_.store(value,std::memory_order_release);
        InterlockedExchange(&native_shadow_resolution_enabled,ready()&&value?1:0);
    }
    bool requested()const{return requested_.load(std::memory_order_acquire);}
    void request_character(bool value) {
        character_requested_.store(value,std::memory_order_release);
        InterlockedExchange(&native_character_shadows_enabled,ready()&&value?1:0);
    }
    bool character_requested()const{return character_requested_.load(std::memory_order_acquire);}
    bool ready()const{return ready_.load(std::memory_order_acquire);}
private:
    std::atomic<bool> requested_{false},character_requested_{false},ready_{false};
    inline static bool installed_=false; // installation runs once before frame hooks
};
}
