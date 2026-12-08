#pragma once
#include <Windows.h>
#include <array>
#include <atomic>
#include <cstring>
#include <cstdint>
#include <map>
#include <mutex>
#include <reshade.hpp>

// Read-only recorder export. Actual resource creation, not an inference from
// menu settings. Depth resources include non-shadow uses; do not label them
// as character/self-shadow maps without a verified pass association.
namespace shadow_telemetry {
constexpr std::uint32_t capacity=512;
struct Row {
    std::uint64_t sequence=0,device=0,handle=0,created_qpc=0;
    std::uint32_t width=0,height=0,format=0,layers=0;
    std::uint32_t levels=0,samples=0,active=0,reserved=0;
};
struct alignas(64) State {
    std::uint64_t magic=0x3157444853484343; // CCHSHDW1
    std::uint32_t version=1,header_size=64,row_size=64,row_count=capacity;
    std::atomic<std::uint32_t> flags{0},reserved{0}; // ready, environment, character
    std::atomic<std::uint64_t> changes{0},overflow{0};
    std::atomic<std::uint64_t> cascade_bindings{0},cascade_failures{0}; // Former reserved words; ABI size unchanged.
    std::array<Row,capacity> rows{};
};
static_assert(sizeof(Row)==64 && offsetof(State,rows)==64);
extern "C" {__declspec(dllexport) inline State ChloeShadowTelemetry;}
inline std::mutex mutex;
inline std::map<std::pair<std::uint64_t,std::uint64_t>,Row *> live;
inline void publish(Row &row, Row value) {
    // External readers recheck the sequence. Interlocked operations bracket
    // the payload so they never accept a partially replaced or reused handle.
    auto seq=reinterpret_cast<volatile LONG64 *>(&row.sequence);
    const auto next=InterlockedIncrement64(seq)+1;
    std::memcpy(reinterpret_cast<char *>(&row)+8,reinterpret_cast<char *>(&value)+8,sizeof(Row)-8);
    InterlockedExchange64(seq,next);
    ChloeShadowTelemetry.changes.fetch_add(1,std::memory_order_relaxed);
}
inline void on_init(reshade::api::device *device,const reshade::api::resource_desc &desc,
                    const reshade::api::subresource_data *,reshade::api::resource_usage,
                    reshade::api::resource resource) {
    using namespace reshade::api;
    if(desc.type!=resource_type::texture_2d || (desc.usage&resource_usage::depth_stencil)==resource_usage::undefined)return;
    std::lock_guard lock(mutex);
    Row *empty=nullptr;
    for(auto &row:ChloeShadowTelemetry.rows) {
        if(row.device==reinterpret_cast<std::uint64_t>(device) && row.handle==resource.handle){empty=&row;break;}
        if(!row.active && !empty)empty=&row;
    }
    if(!empty){ChloeShadowTelemetry.overflow.fetch_add(1,std::memory_order_relaxed);return;}
    LARGE_INTEGER stamp{};QueryPerformanceCounter(&stamp);
    Row value{};value.device=reinterpret_cast<std::uint64_t>(device);value.handle=resource.handle;
    value.created_qpc=stamp.QuadPart;value.width=desc.texture.width;value.height=desc.texture.height;
    value.format=static_cast<std::uint32_t>(desc.texture.format);value.layers=desc.texture.depth_or_layers;
    value.levels=desc.texture.levels;value.samples=desc.texture.samples;value.active=1;
    try {live[{value.device,value.handle}]=empty;}
    catch(...) {ChloeShadowTelemetry.overflow.fetch_add(1,std::memory_order_relaxed);return;}
    publish(*empty,value);
}
inline void on_destroy(reshade::api::device *device,reshade::api::resource resource) {
    std::lock_guard lock(mutex);
    const auto found=live.find({reinterpret_cast<std::uint64_t>(device),resource.handle});
    if(found==live.end())return;
    auto &row=*found->second;Row value=row;value.active=0;publish(row,value);live.erase(found);
}
}
