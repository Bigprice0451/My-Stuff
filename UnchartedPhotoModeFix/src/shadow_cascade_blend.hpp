#pragma once
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <new>
#include <reshade.hpp>
#include "supported_game.hpp"
#include "shadow_cascade_blend.generated.hpp"

extern "C" volatile LONG native_shadow_resolution_enabled;
namespace shadow_cascade_blend {
// These are full container SHA-256 identities, not shader names or partial CRCs.
// A changed game or another add-on's replacement is left untouched.
inline constexpr std::array<std::array<unsigned char,32>,2> identities{{
    {0x93,0x44,0xb7,0xb5,0x34,0xa1,0x68,0xe2,0xc1,0x65,0xf6,0x6b,0x04,0x4a,0x1c,0x35,0xcf,0x42,0x65,0x6b,0xee,0x6c,0x80,0xab,0xb1,0x6f,0x96,0x9a,0xfb,0xdf,0xf7,0x96},
    {0x7c,0x0c,0xe0,0xf9,0x87,0x12,0xaa,0x61,0xc4,0xae,0x3c,0x3b,0x60,0x15,0xd7,0x6f,0x4d,0xa1,0x4b,0x72,0xc0,0x4f,0xf8,0x5e,0xcf,0xaa,0x33,0x18,0x64,0xff,0xbf,0xc0}
}};
inline int identify(const reshade::api::shader_desc &shader) noexcept {
    int kind=shader.code_size==9608?0:shader.code_size==7328?1:-1;
    if(kind<0 || !shader.code || std::memcmp(shader.code,"DXBC",4))return -1;
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    std::array<unsigned char,32> digest{};
    bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(ok)ok=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    if(ok)ok=BCryptHashData(hash,static_cast<PUCHAR>(const_cast<void *>(shader.code)),static_cast<ULONG>(shader.code_size),0)>=0;
    if(ok)ok=BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
    if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
    return ok && digest==identities[kind]?kind:-1;
}
struct Slot {
    std::atomic<std::uint64_t> source{0},replacement{0};
    unsigned kind=0;
};
struct DeviceState {
    std::mutex mutex;
    std::array<Slot,32> slots{};
    std::atomic<unsigned> mask{0};
    std::atomic<unsigned> extent{0};
    std::array<unsigned,2> counts{};
};
inline std::atomic<std::uint64_t> bindings{0},failures{0};
inline std::atomic<unsigned> live_resolve{0},live_prepass{0};
inline thread_local bool internal_creation=false;
inline constexpr std::uint8_t state_guid[16]={0x2f,0x6a,0x8e,0xe9,0xc2,0xfa,0x92,0x4e,0xb7,0x26,0x5b,0xb4,0xd7,0x34,0x31,0x7b};
inline DeviceState *device_state(reshade::api::device *device) {
    std::uint64_t value=0;device->get_private_data(state_guid,&value);return reinterpret_cast<DeviceState *>(value);
}

inline void initialize_device(reshade::api::device *device) {
    if(device->get_api()!=reshade::api::device_api::d3d12 || device_state(device))return;
    auto *state=new(std::nothrow) DeviceState;
    if(state)device->set_private_data(state_guid,reinterpret_cast<std::uint64_t>(state));else ++failures;
}
inline void on_init_device(reshade::api::device *device) {
    if(supported_game::current()==supported_game::Target::uncharted4)initialize_device(device);
}
inline void on_init(reshade::api::device *device,reshade::api::pipeline_layout layout,
                    std::uint32_t count,const reshade::api::pipeline_subobject *parts,reshade::api::pipeline source) {
    if(internal_creation || !source.handle || !parts || count>64)return;
    auto *state=device_state(device);if(!state)return;
    using Type=reshade::api::pipeline_subobject_type;
    for(std::uint32_t i=0;i<count;++i) {
        if(parts[i].type!=Type::compute_shader || parts[i].count!=1 || !parts[i].data)continue;
        auto desc=*static_cast<const reshade::api::shader_desc *>(parts[i].data);
        const int kind=identify(desc);if(kind<0)return;
        std::array<reshade::api::pipeline_subobject,64> clone{};std::copy_n(parts,count,clone.data());
        desc.code=kind==0?bytecode::resolve_blend:bytecode::prepass_blend;
        desc.code_size=kind==0?sizeof(bytecode::resolve_blend):sizeof(bytecode::prepass_blend);
        desc.entry_point=nullptr;clone[i].data=&desc;
        reshade::api::pipeline replacement{};
        internal_creation=true;const bool created=device->create_pipeline(layout,count,clone.data(),&replacement);internal_creation=false;
        if(!created || !replacement.handle){++failures;reshade::log::message(reshade::log::level::error,"U4 cascade blend: pipeline creation failed; native shader retained.");return;}
        bool published=false,duplicate=false;
        {std::lock_guard lock(state->mutex);
            Slot *slot=nullptr;
            for(auto &s:state->slots){if(s.source.load()==source.handle)duplicate=true;if(!s.source.load()&&!slot)slot=&s;}
            if(slot&&!duplicate){
                slot->kind=kind;slot->replacement.store(replacement.handle,std::memory_order_relaxed);
                slot->source.store(source.handle,std::memory_order_release);
                state->extent.store(std::max(state->extent.load(),static_cast<unsigned>(slot-state->slots.data()+1)),std::memory_order_release);
                ++state->counts[kind];state->mask.fetch_or(1u<<kind,std::memory_order_release);
                (kind==0?live_resolve:live_prepass).fetch_add(1);published=true;
            }
        }
        // ReShade creation/destruction can issue callbacks. Neither API call
        // runs under our lock; duplicate init notifications retire their clone.
        if(!published){if(!duplicate)++failures;device->destroy_pipeline(replacement);return;}
        reshade::log::message(reshade::log::level::info,kind==0?"U4 cascade blend: exact sun resolve shader matched.":"U4 cascade blend: exact penumbra shader matched.");
        return;
    }
}
inline void on_bind(reshade::api::command_list *commands,reshade::api::pipeline_stage stages,reshade::api::pipeline pipeline) {
    if((stages&reshade::api::pipeline_stage::compute_shader)==static_cast<reshade::api::pipeline_stage>(0) ||
       !native_shadow_resolution_enabled)return;
    auto *state=device_state(commands->get_device());
    // Both passes must be available on this device before either is used.
    if(!state || state->mask.load(std::memory_order_acquire)!=3)return;
    for(unsigned i=0,end=state->extent.load(std::memory_order_acquire);i<end;++i){auto &slot=state->slots[i];if(slot.source.load(std::memory_order_acquire)==pipeline.handle && pipeline.handle) {
        const auto replacement=slot.replacement.load(std::memory_order_relaxed);
        if(replacement){commands->bind_pipeline(reshade::api::pipeline_stage::compute_shader,{replacement});++bindings;}
        return;
    }}
}
inline void on_destroy(reshade::api::device *device,reshade::api::pipeline pipeline) {
    auto *state=device_state(device);if(!state)return;
    std::uint64_t replacement=0;
    {std::lock_guard lock(state->mutex);
        for(auto &slot:state->slots)if(slot.source.load()==pipeline.handle && pipeline.handle) {
            slot.source.store(0,std::memory_order_release);replacement=slot.replacement.exchange(0);
            if(--state->counts[slot.kind]==0)state->mask.fetch_and(~(1u<<slot.kind),std::memory_order_release);
            (slot.kind==0?live_resolve:live_prepass).fetch_sub(1);break;
        }
    }
    // Destroy callbacks can re-enter; release the lock first. Engine pipeline
    // retirement supplies the same GPU-lifetime boundary for its clone.
    if(replacement)device->destroy_pipeline({replacement});
}
inline void on_destroy_device(reshade::api::device *device) {
    auto *state=device_state(device);if(!state)return;
    for(auto &slot:state->slots){const auto source=slot.source.load();if(source)on_destroy(device,{source});}
    device->set_private_data(state_guid,0);delete state;
}
}
