#pragma once
#include <cmath>
#include <cstdint>

namespace photo_dof
{
struct Input
{
    bool photo_active=false,requested=false;
    std::uint32_t post_mask=0;
    float strength=0,focus=0,aperture=0,focal_length=0;
};
enum class Decision { preserve, disable, enable };
inline Decision resolve(const Input &input)
{
    if(!input.photo_active)return Decision::preserve;
    if(!input.requested)return Decision::disable;
    if(!std::isfinite(input.strength)||input.strength<0||input.strength>1||
        !std::isfinite(input.focus)||input.focus<0.5f||input.focus>100||
        !std::isfinite(input.aperture)||input.aperture<=0||input.aperture>1000||
        !std::isfinite(input.focal_length)||input.focal_length<=0||input.focal_length>10000)
        return Decision::preserve;
    // Respect the renderer's pass availability. Photo Mode must not resurrect
    // a disabled post-processing pipeline or allocate unavailable targets.
    if(!(input.post_mask&2)||input.strength==0)return Decision::disable;
    return Decision::enable;
}
}
