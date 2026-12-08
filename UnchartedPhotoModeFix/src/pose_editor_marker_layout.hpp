#pragma once
#include <array>
#include <algorithm>
#include <numeric>
#include "pose_editor_popup_layout.hpp"
namespace pose_editor::marker_layout
{
struct Candidate {float x=0,y=0,radius=0,depth=0;int priority=0;bool visible=false;};
// Bits correspond to blue limits (-2), red position (-1), dot (0), menu (1).
inline popup_layout::Rect bounds(const Candidate &c,int action)
{
    const float r=c.radius+2;
    return {c.x+action*c.radius*2.7f-r,c.y-r,r*2,r*2};
}
template<std::size_t N> std::array<std::uint8_t,N> arrange(const std::array<Candidate,N> &points,
    popup_layout::Rect viewport,std::span<const popup_layout::Rect> panels)
{
    std::array<std::uint8_t,N> result{};std::array<unsigned,N> order{};
    std::iota(order.begin(),order.end(),0);
    std::stable_sort(order.begin(),order.end(),[&](unsigned a,unsigned b){
        if(points[a].priority!=points[b].priority)return points[a].priority>points[b].priority;
        // Centimetre depth buckets avoid jitter between nearly coincident pivots.
        return std::floor(points[a].depth*100)<std::floor(points[b].depth*100);
    });
    std::array<popup_layout::Rect,N*4> occupied{};std::size_t count=0;
    auto accept=[&](popup_layout::Rect rect){
        if(!popup_layout::valid(rect)||!popup_layout::contains(viewport,rect))return false;
        for(auto panel:panels)if(popup_layout::valid(panel)&&popup_layout::overlaps(rect,panel))return false;
        for(std::size_t i=0;i<count;++i)if(popup_layout::overlaps(rect,occupied[i]))return false;
        occupied[count++]=rect;return true;
    };
    // The active/hovered control gets room for its shortcuts first. Other
    // controls retain their anatomical position; they never fan out into space.
    for(auto i:order)if(points[i].visible&&points[i].priority>0)
    {
        if(!accept(bounds(points[i],0)))continue;result[i]|=4;
        for(int action:{-2,-1,1})if(accept(bounds(points[i],action)))result[i]|=1u<<(action+2);
    }
    for(auto i:order)if(points[i].visible&&points[i].priority<=0&&accept(bounds(points[i],0)))result[i]|=4;
    for(auto i:order)if(result[i]&4)
        for(int action:{-2,-1,1})if(!(result[i]&(1u<<(action+2)))&&accept(bounds(points[i],action)))result[i]|=1u<<(action+2);
    return result;
}
}
