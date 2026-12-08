#pragma once
#include "native_photo_freeze.hpp"
#include "lockpick_camera_profile.hpp"
#include "native_camera_recenter_offsets.h"
#include "native_camera_outfit.hpp"
#include <MinHook.h>

namespace native_camera_recenter
{
struct State
{
    void *trampoline=nullptr;
    std::uintptr_t skip=0,edge_type=0,strafe_type=0;
    LONG enabled=0,requested=0;
    std::uint32_t lockpick_id=0,sri_id=0,hang_id=0,sari_type=0;
    LONG64 hits=0;
    LONG original_other_outfits=1,padding=0;
    std::uintptr_t player_vtable=0;
    std::uintptr_t global_player=0;
};
static_assert(sizeof(State)==RECENTER_STATE_SIZE&&offsetof(State,hits)==RECENTER_HITS&&
    offsetof(State,requested)==RECENTER_REQUESTED&&
    offsetof(State,original_other_outfits)==RECENTER_ORIGINAL_OTHER_OUTFITS&&
    offsetof(State,player_vtable)==RECENTER_PLAYER_VTABLE&&
    offsetof(State,global_player)==RECENTER_GLOBAL_PLAYER);
extern "C" State native_camera_recenter_state;
extern "C" void native_camera_recenter_hook();
class Runtime
{
public:
    bool install(std::uintptr_t base,bool hash_verified)
    {
        if(!base||!hash_verified||attempted_)return false;
        attempted_=true;
        constexpr std::array<std::uint8_t,13> gate{0x44,0x38,0x35,0x58,0xA2,0xEF,0x02,0x0F,0x84,0x99,0x0D,0x00,0x00};
        constexpr std::array<std::uint8_t,24> cleanup{0x49,0x8D,0x8F,0x30,0x03,0,0,0xE8,0x1B,0x87,0,0,0x49,0x8D,0x8F,0x08,0x05,0,0,0xE8,0x5F,0xEA,0xA1,0xFF};
        std::array<std::uint8_t,13> actual{};std::array<std::uint8_t,24> actual_cleanup{};
        std::uintptr_t edge_update=0,strafe_update=0;
        if(!native_photo::read(base+gate_rva,actual)||actual!=gate||
            !native_photo::read(base+skip_rva,actual_cleanup)||actual_cleanup!=cleanup||
            !native_photo::read(base+0x2985388+0x1F0,edge_update)||edge_update!=base+0x71FB10||
            !native_photo::read(base+0x298E820+0x1F0,strafe_update)||strafe_update!=base+0x7783B0)return false;
        const auto init=MH_Initialize();if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)return false;
        auto &state=native_camera_recenter_state;
        void *site=reinterpret_cast<void *>(base+gate_rva);
        if(MH_CreateHook(site,reinterpret_cast<void *>(&native_camera_recenter_hook),&state.trampoline)!=MH_OK)return false;
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&native_camera_recenter_hook),&pinned)){MH_RemoveHook(site);return false;}
        state.skip=base+skip_rva;state.edge_type=base+0x2985388;state.strafe_type=base+0x298E820;
        state.lockpick_id=action_camera::ordinary_settings;state.sri_id=action_camera::sri_den_settings;state.hang_id=action_camera::ledge_hang_settings;
        state.sari_type=camera_outfit::sari_chloe_type;
        state.player_vtable=base+camera_outfit::player_vtable_rva;
        state.global_player=base+camera_outfit::player_handle_rva;
        InterlockedExchange(&state.original_other_outfits,1);
        if(MH_EnableHook(site)!=MH_OK){MH_RemoveHook(site);return false;}
        InterlockedExchange(&state.enabled,1);return true;
    }
    bool ready()const{return InterlockedCompareExchange(&native_camera_recenter_state.enabled,0,0)==1;}
    void request(bool disable){InterlockedExchange(&native_camera_recenter_state.requested,disable?1:0);}
    void request_outfit_gate(bool use_original){InterlockedExchange(&native_camera_recenter_state.original_other_outfits,use_original?1:0);}
private:
    static constexpr std::uintptr_t gate_rva=0x7790D3,skip_rva=0x779E79;
    bool attempted_=false;
};
}
