#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace photo_frame
{
enum class Extension { middle, reflected_border, solid_bars };
struct Profile {std::string_view asset;float left,right;Extension extension=Extension::middle;};
// Measured against the original 1920 x 1080 assets. Fixed side panels include
// the entire decoration. Only a plain border/screen gap is stretched. Henna
// and paper instead gain reflected border pieces at their measured seams,
// retaining every original motif and its horizontal/vertical proportions.
inline constexpr std::array profiles{
    Profile{"photo-frame-black",96,1824},
    Profile{"photo-frame-white",80,1840},
    Profile{"photo-frame-rounded",120,1800},
    Profile{"photo-frame-classiccrt",144,1776},
    Profile{"photo-frame-filmbars",0,1920,Extension::solid_bars},
    Profile{"photo-frame-oldpaper",640,1280,Extension::reflected_border},
    Profile{"photo-frame-ndi",160,1560},
    Profile{"chloe_mobile_phone",950,1170},
    Profile{"henna",640,1280,Extension::reflected_border},
    Profile{"emblem",920,1600},
    Profile{"social_frame",480,1440},
    Profile{"team_sticker_frame",96,1400},
    Profile{"nadine_sticker",96,1460},
    Profile{"chloe_sticker",96,1460},
    Profile{"asav_sticker",96,1460}
};
inline int find_profile(std::string_view path)
{
    constexpr std::string_view prefix="photo-mode-frames/";
    if(!path.starts_with(prefix))return -1;
    path.remove_prefix(prefix.size());
    if(path.starts_with("Updates/"))path.remove_prefix(8);
    if(path.ends_with(".dds"))path.remove_suffix(4);
    for(unsigned i=0;i<profiles.size();++i)if(profiles[i].asset==path)return static_cast<int>(i);
    return -1;
}
struct Strip {float source_left,source_right,left,right;};
struct Layout {std::array<Strip,7> strips{};unsigned count=0;};
inline Layout make_layout(int profile,std::uint32_t width,std::uint32_t height)
{
    Layout result{};
    if(profile<0||static_cast<unsigned>(profile)>=profiles.size()||height<64||width<64||width>32768||height>32768)return result;
    const float aspect=float(width)/float(height);
    if(aspect<=16.0f/9.0f+0.001f||aspect>4)return result;
    const auto &p=profiles[static_cast<unsigned>(profile)];
    if(p.extension==Extension::solid_bars)return result; // already full width; no shapes to distort
    const float extent=1080*aspect,extra=extent-1920;
    const auto add=[&](float from,float to,float left,float right)
    {result.strips[result.count++]={from/1920,to/1920,left/extent,right/extent};};
    add(0,p.left,0,p.left);
    if(p.extension==Extension::middle)
    {
        add(p.left,p.right,p.left,p.right+extra);
        add(p.right,1920,p.right+extra,extent);
    }
    else
    {
        const float fold=extra/4;
        if(fold>p.left||fold>1920-p.right)return {};
        add(p.left,p.left-fold,p.left,p.left+fold);
        add(p.left-fold,p.left,p.left+fold,p.left+2*fold);
        add(p.left,p.right,p.left+2*fold,p.right+2*fold);
        add(p.right,p.right+fold,p.right+2*fold,p.right+3*fold);
        add(p.right+fold,p.right,p.right+3*fold,p.right+4*fold);
        add(p.right,1920,p.right+extra,extent);
    }
    return result;
}
struct Vertex {float x,y,z,u,v;std::array<float,11> rest;};
struct Quad {std::array<Vertex,4> vertices;float trailing;};
static_assert(sizeof(Vertex)==0x40&&sizeof(Quad)==0x104);
inline bool native_fullscreen(const Quad &q)
{
    constexpr std::array<float,4> x{0,1280,1280,0},y{0,0,720,720},u{0,1,1,0},v{1,1,0,0};
    if(q.trailing!=0)return false;
    for(unsigned i=0;i<4;++i)
    {
        const auto &vertex=q.vertices[i];
        if(vertex.x!=x[i]||vertex.y!=y[i]||vertex.u!=u[i]||vertex.v!=v[i])return false;
    }
    return true;
}
inline Quad slice(const Quad &original,const Strip &strip)
{
    auto result=original;
    for(unsigned i=0;i<4;++i)
    {
        const bool right=i==1||i==2;
        result.vertices[i].x=1280*(right?strip.right:strip.left);
        result.vertices[i].u=right?strip.source_right:strip.source_left;
    }
    return result;
}
}
