#pragma once
#include <cmath>
#include <cstdint>

namespace ultrawide
{
struct Dimensions
{
    std::uint32_t width=0,height=0;
    bool operator==(const Dimensions &) const = default;
};
static_assert(sizeof(Dimensions)==8);
inline bool supported(Dimensions size)
{
    return (size.width==3440&&size.height==1440)||(size.width==2560&&size.height==1080);
}
inline float aspect(Dimensions size)
{
    return supported(size)?float(size.width)/float(size.height):0.0f;
}
// Enlarge only the visibility volume. The actual projection/FOV is unchanged.
// Six percent is a modest guard band for objects crossing the visible border;
// near/far planes, distance limits, occlusion and secondary views remain native.
inline constexpr float visibility_margin=1.06f;
inline bool expand_visibility(float inverse_aspect,float &horizontal_cotangent)
{
    if(!std::isfinite(inverse_aspect)||inverse_aspect<0.4f||inverse_aspect>0.45f||
        !std::isfinite(horizontal_cotangent)||horizontal_cotangent<0.001f||horizontal_cotangent>1000)return false;
    horizontal_cotangent/=visibility_margin;
    return true;
}
}
