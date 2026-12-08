#pragma once
#include "photo_thumbnail.hpp"

namespace pose_preview::color
{
// Values match the pinned ReShade 6.8 color-space enum and imgui_hdr.hlsl.
enum class Space : unsigned {unknown=0,srgb=1,scrgb=2,pq=3,hlg=4};
struct Profile
{
    Space space=Space::unknown;
    float white_nits=203;
    bool operator==(const Profile &)const=default;
};
inline float pq(float linear)
{
    const float p=std::pow(std::max(linear,0.0f),.1593017578125f);
    return std::pow((.8359375f+18.8515625f*p)/(1+18.6875f*p),78.84375f);
}
inline float hlg(float linear)
{return linear<=1.0f/12?std::sqrt(3*linear):.17883277f*std::log(12*linear-.28466892f)+.5599107146f;}
inline std::array<float,3> overlay_color(std::array<float,3> rgb,Profile profile)
{
    if(profile.space==Space::srgb)return rgb;
    // This intentionally matches ReShade's GUI gamma 2.2, rather than the
    // separate sRGB/HDR screenshot decoder's transfer curve.
    for(auto &c:rgb)c=std::pow(std::clamp(c,0.0f,1.0f),2.2f);
    if(profile.space==Space::scrgb)
    {for(auto &c:rgb)c*=profile.white_nits/80;return rgb;}
    const auto c=rgb;
    rgb={.627403915f*c[0]+.329283029f*c[1]+.043313067f*c[2],
         .069097288f*c[0]+.919540405f*c[1]+.011362316f*c[2],
         .016391439f*c[0]+.088013306f*c[1]+.895595253f*c[2]};
    for(auto &v:rgb)v=profile.space==Space::pq?pq(v*profile.white_nits/10000):hlg(v*profile.white_nits/1000);
    return rgb;
}
inline bool prepare(const photo_thumbnail::Image &image,Profile profile,std::vector<float> &rgba)
{
    if(profile.space<Space::srgb||profile.space>Space::hlg||!std::isfinite(profile.white_nits)||
       profile.white_nits<=0||profile.white_nits>10000||!image.width||!image.height||image.width>320||image.height>320||
       image.bgra.size()!=std::size_t(image.width)*image.height*4)return false;
    const auto white=overlay_color({1,1,1},profile);
    std::vector<float> result(image.bgra.size());
    for(std::size_t i=0;i<result.size();i+=4)
    {
        auto rgb=overlay_color({image.bgra[i+2]/255.0f,image.bgra[i+1]/255.0f,image.bgra[i]/255.0f},profile);
        // ReShade converts the white ImGui vertex color, then multiplies the
        // sampled texture afterward. Store a ratio so that multiplication
        // produces the correctly encoded HDR pixel, not a darkened SDR pixel.
        for(unsigned c=0;c<3;++c)result[i+c]=rgb[c]/white[c];
        result[i+3]=image.bgra[i+3]/255.0f;
    }
    rgba=std::move(result);return true;
}
}
