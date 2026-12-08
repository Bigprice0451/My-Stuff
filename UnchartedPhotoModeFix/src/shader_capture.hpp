#pragma once
#include <Windows.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>
#include "performance_capture.hpp"
#include <reshade.hpp>

// Recorder-owned diagnostics, never a shader replacement. Creation callbacks
// retain immutable DXBC/DXIL containers; bindings only count while recording.
// No allocation, mutex, file I/O or game-memory query in the binding callback.
// See SHADER-CAPTURE.md for the ABI and the limits of command-recording evidence.
namespace shader_capture
{
inline constexpr std::uint32_t pipeline_capacity=65536, shader_capacity=32768;
inline constexpr std::size_t byte_capacity=256*1024*1024, max_shader_bytes=4*1024*1024;
inline constexpr std::size_t lookup_capacity=pipeline_capacity*2, max_probes=64;
inline constexpr std::uint32_t tombstone=0xFFFFFFFF;
struct alignas(64) Shader
{
    std::uint64_t bytes=0, size=0;
    std::array<std::uint8_t,16> container_digest{};
    std::array<std::uint64_t,4> reserved{};
};
struct alignas(64) Pipeline
{
    std::uint64_t device=0, handle=0, layout=0;
    std::array<std::uint32_t,8> shaders{}; // VS, HS, DS, GS, PS, CS, AS, MS; 1-based IDs
    std::array<std::uint32_t,8> target_formats{};
    std::uint32_t target_count=0, depth_format=0, sample_count=1, topology=0;
    std::uint32_t incomplete=0;
    std::array<std::uint32_t,5> reserved{};
};
struct Usage
{
    std::atomic<std::uint64_t> bindings{0}, last_qpc{0};
};
struct alignas(64) State
{
    std::uint64_t magic=0x3152444853484343; // CCHSHDR1
    std::uint32_t version=1, header_size=128;
    std::uint32_t pipeline_limit=pipeline_capacity, shader_limit=shader_capacity;
    std::uint32_t pipeline_size=sizeof(Pipeline), shader_size=sizeof(Shader);
    std::uint32_t usage_size=sizeof(Usage), reserved=0;
    std::atomic<std::uint32_t> pipeline_count{0}, shader_count{0};
    std::atomic<std::uint64_t> retained_bytes{0}, rejected_shaders{0}, rejected_pipelines{0}, unknown_bindings{0};
    std::array<std::uint64_t,6> padding{};
    std::array<Pipeline,pipeline_capacity> pipelines{};
    std::array<Shader,shader_capacity> shaders{};
    std::array<Usage,pipeline_capacity> usage{};
};
static_assert(sizeof(Shader)==64 && sizeof(Pipeline)==128 && sizeof(Usage)==16);
static_assert(offsetof(State,pipelines)==128 && std::atomic<std::uint32_t>::is_always_lock_free);
extern "C" { __declspec(dllexport) inline State ChloeShaderTelemetry; }
inline auto &state=ChloeShaderTelemetry;
inline std::array<std::atomic<std::uint32_t>,lookup_capacity> lookup{};
inline std::mutex creation_mutex;
inline std::vector<std::unique_ptr<std::uint8_t[]>> retained;
inline std::unordered_multimap<std::uint64_t,std::uint32_t> shader_index;

inline std::size_t bucket(std::uint64_t device,std::uint64_t handle) noexcept
{
    auto x=handle^(device+0x9e3779b97f4a7c15ULL);
    x^=x>>30; x*=0xbf58476d1ce4e5b9ULL; x^=x>>27; x*=0x94d049bb133111ebULL;
    return (x^(x>>31))&(lookup_capacity-1);
}
inline std::uint32_t find(std::uint64_t device,std::uint64_t handle) noexcept
{
    const auto start=bucket(device,handle);
    for(std::size_t i=0;i<max_probes;++i)
    {
        const auto id=lookup[(start+i)&(lookup_capacity-1)].load(std::memory_order_acquire);
        if(!id)return 0;
        if(id==tombstone)continue;
        const auto &row=state.pipelines[id-1];
        if(row.device==device && row.handle==handle)return id;
    }
    return 0;
}
inline std::uint32_t retain_shader(const reshade::api::shader_desc &desc)
{
    const auto reject=[](){state.rejected_shaders.fetch_add(1,std::memory_order_relaxed);return 0u;};
    if(!desc.code || desc.code_size<32 || desc.code_size>max_shader_bytes)return reject();
    const auto *code=static_cast<const std::uint8_t *>(desc.code);
    std::uint32_t declared=0; std::memcpy(&declared,code+24,4);
    if(std::memcmp(code,"DXBC",4) || declared!=desc.code_size)return reject();
    std::uint64_t a=0,b=0; std::memcpy(&a,code+4,8);std::memcpy(&b,code+12,8);
    const auto key=a^b^desc.code_size;
    const auto range=shader_index.equal_range(key);
    for(auto it=range.first;it!=range.second;++it)
    {
        const auto &row=state.shaders[it->second-1];
        if(row.size==desc.code_size && !std::memcmp(reinterpret_cast<const void *>(row.bytes),code,row.size))
            return it->second;
    }
    const auto count=state.shader_count.load(std::memory_order_relaxed);
    const auto total=state.retained_bytes.load(std::memory_order_relaxed);
    if(count==shader_capacity || desc.code_size>byte_capacity-total)return reject();
    if(retained.capacity()<shader_capacity)retained.reserve(shader_capacity);
    auto copy=std::make_unique<std::uint8_t[]>(desc.code_size);
    std::memcpy(copy.get(),code,desc.code_size);
    const auto address=reinterpret_cast<std::uintptr_t>(copy.get());
    // Prepare allocations before publishing an immutable row to the reader.
    shader_index.emplace(key,count+1);
    retained.push_back(std::move(copy));
    auto &row=state.shaders[count]; row.bytes=address;row.size=desc.code_size;
    std::memcpy(row.container_digest.data(),code+4,16);
    state.retained_bytes.store(total+desc.code_size,std::memory_order_relaxed);
    state.shader_count.store(count+1,std::memory_order_release);
    return count+1;
}
inline int shader_slot(reshade::api::pipeline_subobject_type type) noexcept
{
    using T=reshade::api::pipeline_subobject_type;
    switch(type)
    {
        case T::vertex_shader:return 0; case T::hull_shader:return 1;
        case T::domain_shader:return 2; case T::geometry_shader:return 3;
        case T::pixel_shader:return 4; case T::compute_shader:return 5;
        case T::amplification_shader:return 6; case T::mesh_shader:return 7;
        default:return -1;
    }
}
inline void initialize(std::uint64_t device,std::uint64_t handle,std::uint64_t layout,
                       std::uint32_t count,const reshade::api::pipeline_subobject *objects) noexcept
{
    if(!handle || !objects || count>64)return;
    try
    {
        std::lock_guard lock(creation_mutex);
        Pipeline row{};row.device=device;row.handle=handle;row.layout=layout;
        bool has_shader=false;
        using T=reshade::api::pipeline_subobject_type;
        for(std::uint32_t i=0;i<count;++i)
        {
            const auto &part=objects[i]; if(!part.count || !part.data)continue;
            const auto slot=shader_slot(part.type);
            if(slot>=0)
            {
                has_shader=true;
                if(part.count!=1){row.incomplete=1;continue;}
                row.shaders[slot]=retain_shader(*static_cast<const reshade::api::shader_desc *>(part.data));
                if(!row.shaders[slot])row.incomplete=1;
            }
            else if(part.type==T::render_target_formats)
            {
                row.target_count=(part.count>8)?8:part.count;
                if(part.count>8)row.incomplete=1;
                std::memcpy(row.target_formats.data(),part.data,row.target_count*4);
            }
            else if(part.count==1)
            {
                if(part.type==T::depth_stencil_format)std::memcpy(&row.depth_format,part.data,4);
                if(part.type==T::sample_count)std::memcpy(&row.sample_count,part.data,4);
                if(part.type==T::primitive_topology)std::memcpy(&row.topology,part.data,4);
            }
        }
        if(!has_shader)return;
        const auto prior=find(device,handle);
        if(prior && !std::memcmp(&row,&state.pipelines[prior-1],sizeof(row)))return;
        const auto start=bucket(device,handle);
        std::size_t selected=lookup_capacity;
        for(std::size_t i=0;i<max_probes;++i)
        {
            const auto at=(start+i)&(lookup_capacity-1);
            const auto id=lookup[at].load(std::memory_order_relaxed);
            if(id==prior && prior){selected=at;break;}
            if((!id || id==tombstone) && selected==lookup_capacity)selected=at;
            if(!id)break;
        }
        const auto index=state.pipeline_count.load(std::memory_order_relaxed);
        if(index==pipeline_capacity || selected==lookup_capacity)
        {state.rejected_pipelines.fetch_add(1,std::memory_order_relaxed);return;}
        state.pipelines[index]=row;
        state.pipeline_count.store(index+1,std::memory_order_release);
        lookup[selected].store(index+1,std::memory_order_release);
    }
    catch(...){state.rejected_pipelines.fetch_add(1,std::memory_order_relaxed);}
}
inline void retire(std::uint64_t device,std::uint64_t handle) noexcept
{
    std::lock_guard lock(creation_mutex);
    const auto start=bucket(device,handle);
    for(std::size_t i=0;i<max_probes;++i)
    {
        auto &entry=lookup[(start+i)&(lookup_capacity-1)];
        const auto id=entry.load(std::memory_order_relaxed);
        if(!id)return;
        if(id==tombstone)continue;
        const auto &row=state.pipelines[id-1];
        if(row.device==device && row.handle==handle){entry.store(tombstone,std::memory_order_release);return;}
    }
}
inline void bind(std::uint64_t device,std::uint64_t handle) noexcept
{
    if(!performance_capture::active() || !handle)return;
    const auto id=find(device,handle);
    if(!id){state.unknown_bindings.fetch_add(1,std::memory_order_relaxed);return;}
    auto &usage=state.usage[id-1];
    usage.last_qpc.store(performance_capture::qpc(),std::memory_order_relaxed);
    usage.bindings.fetch_add(1,std::memory_order_release);
}
inline void on_init(reshade::api::device *device,reshade::api::pipeline_layout layout,
                    std::uint32_t count,const reshade::api::pipeline_subobject *parts,reshade::api::pipeline pipeline)
{
    if(device->get_api()==reshade::api::device_api::d3d12)
        initialize(reinterpret_cast<std::uintptr_t>(device),pipeline.handle,layout.handle,count,parts);
}
inline void on_destroy(reshade::api::device *device,reshade::api::pipeline pipeline)
{ retire(reinterpret_cast<std::uintptr_t>(device),pipeline.handle); }
inline void on_bind(reshade::api::command_list *commands,reshade::api::pipeline_stage,reshade::api::pipeline pipeline)
{
    if(performance_capture::active())
        bind(reinterpret_cast<std::uintptr_t>(commands->get_device()),pipeline.handle);
}
} // namespace shader_capture
