#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
namespace render_scale {
enum class Preset : int { native, quality, balanced, performance, custom };
inline constexpr std::array<int,4> standard_percent{100,67,58,50};
inline int clamp_percent(int value){return std::clamp(value,1,100);}
inline int percent(int preset,int custom){return preset>=0&&preset<4?standard_percent[preset]:clamp_percent(custom);}
inline unsigned dimension(unsigned native,int percent){
    if(!native)return 0;
    percent=clamp_percent(percent);
    if(percent==100)return native;
    // Even input extents suit all three backends. Round once from output, never
    // from a previous input extent, so repeated switches cannot shrink it again.
    const auto scaled=(static_cast<std::uint64_t>(native)*percent+100)/200*2;
    return static_cast<unsigned>(std::clamp<std::uint64_t>(scaled,1,native));
}
}
