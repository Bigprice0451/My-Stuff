#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

namespace pose_editor::popup_layout
{
struct Rect {float x=0,y=0,width=0,height=0;};
inline bool valid(Rect r)
{return std::isfinite(r.x)&&std::isfinite(r.y)&&std::isfinite(r.width)&&std::isfinite(r.height)&&r.width>0&&r.height>0;}
inline bool overlaps(Rect a,Rect b)
{return a.x<b.x+b.width&&b.x<a.x+a.width&&a.y<b.y+b.height&&b.y<a.y+a.height;}
inline bool contains(Rect outer,Rect inner)
{return inner.x>=outer.x&&inner.y>=outer.y&&inner.x+inner.width<=outer.x+outer.width&&inner.y+inner.height<=outer.y+outer.height;}
inline bool same(Rect a,Rect b)
{return std::abs(a.x-b.x)<.5f&&std::abs(a.y-b.y)<.5f&&std::abs(a.width-b.width)<.5f&&std::abs(a.height-b.height)<.5f;}
// Recover a manually positioned window after a viewport change without
// snapping it back beside the limb. Manual placement belongs to the user.
inline std::optional<Rect> keep_visible(Rect viewport,Rect window)
{
    if(!valid(viewport)||!valid(window))return {};
    window.width=std::min(window.width,viewport.width);window.height=std::min(window.height,viewport.height);
    window.x=std::clamp(window.x,viewport.x,viewport.x+viewport.width-window.width);
    window.y=std::clamp(window.y,viewport.y,viewport.y+viewport.height-window.height);
    return window;
}
// Subtract protected rectangles, then choose a nearby free area. A shorter
// window scrolls; it never expands over the limb to fit all its controls.
inline std::optional<Rect> place(Rect viewport,std::span<const Rect> obstacles,float anchor_x,float anchor_y,
                                 float scale,std::optional<Rect> previous={})
{
    if(!valid(viewport)||!std::isfinite(anchor_x)||!std::isfinite(anchor_y)||!std::isfinite(scale)||scale<=0)return {};
    std::vector<Rect> free{viewport};
    for(const auto obstacle:obstacles)
    {
        if(!valid(obstacle))continue;
        std::vector<Rect> next;
        for(const auto r:free)
        {
            if(!overlaps(r,obstacle)){next.push_back(r);continue;}
            const auto left=std::max(r.x,obstacle.x),right=std::min(r.x+r.width,obstacle.x+obstacle.width);
            const auto top=std::max(r.y,obstacle.y),bottom=std::min(r.y+r.height,obstacle.y+obstacle.height);
            for(const Rect piece: {Rect{r.x,r.y,left-r.x,r.height},Rect{right,r.y,r.x+r.width-right,r.height},
                                  Rect{left,r.y,right-left,top-r.y},Rect{left,bottom,right-left,r.y+r.height-bottom}})
                if(valid(piece))next.push_back(piece);
        }
        free=std::move(next);
    }
    if(previous&&valid(*previous)&&previous->width>=220*scale&&previous->height>=160*scale)
        for(const auto r:free)if(contains(r,*previous))return previous;
    std::optional<Rect> best;float best_score=-1e30f;
    for(const auto r:free)
    {
        const float width=std::min(r.width,360*scale),height=std::min(r.height,520*scale);
        if(width<220*scale||height<160*scale)continue;
        const float x=std::clamp(anchor_x+30*scale,r.x,r.x+r.width-width);
        const float y=std::clamp(anchor_y-height*.3f,r.y,r.y+r.height-height);
        const float distance=std::hypot(x+width*.5f-anchor_x,y+height*.5f-anchor_y);
        const float score=width*height/(360*520*scale*scale)*1000-distance/scale;
        if(score>best_score){best=Rect{x,y,width,height};best_score=score;}
    }
    return best;
}
}
