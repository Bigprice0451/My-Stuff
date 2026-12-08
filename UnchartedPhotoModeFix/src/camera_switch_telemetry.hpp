#pragma once
#include "camera_switch.hpp"
#include <atomic>
#include <cstddef>

namespace camera_switch
{
// A read-only, versioned export for Chloe Performance Recorder. This contains
// the configured binding, not a key log. The render thread is its sole writer.
struct Telemetry
{
    std::uint64_t magic=0x315753434F4C4843;
    std::uint32_t version=1,size=56;
    std::atomic<std::uint32_t> sequence{0},key{'L'},standard{0},timed{0},seconds{10},weight_milli{1000},remaining_ms{0},switches{0},exploration{0},cutscene_milli{0};
};
static_assert(sizeof(Telemetry)==56&&offsetof(Telemetry,sequence)==16&&offsetof(Telemetry,switches)==44);
extern "C" {__declspec(dllexport) inline Telemetry ChloeCameraSwitchTelemetry;}
inline void publish(const Settings &settings,const Toggle &toggle,double now,bool exploration=false,float cutscene_weight=0)
{
    auto &s=ChloeCameraSwitchTelemetry;
    s.sequence.fetch_add(1,std::memory_order_seq_cst);
    if(s.standard.load(std::memory_order_relaxed)!=toggle.standard())s.switches.fetch_add(1,std::memory_order_relaxed);
    s.cutscene_milli.store(static_cast<unsigned>(std::lround(cutscene_weight*1000)),std::memory_order_relaxed);
    s.exploration.store(exploration,std::memory_order_relaxed);
    s.key.store(settings.key,std::memory_order_relaxed);s.standard.store(toggle.standard(),std::memory_order_relaxed);
    s.timed.store(settings.timed,std::memory_order_relaxed);s.seconds.store(settings.seconds,std::memory_order_relaxed);
    s.weight_milli.store(static_cast<unsigned>(std::lround(toggle.weight()*1000)),std::memory_order_relaxed);
    s.remaining_ms.store(static_cast<unsigned>(std::ceil(toggle.remaining(now)*1000)),std::memory_order_relaxed);
    s.sequence.fetch_add(1,std::memory_order_seq_cst);
}
}
