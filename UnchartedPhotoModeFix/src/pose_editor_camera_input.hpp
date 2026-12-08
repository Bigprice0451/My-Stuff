#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace pose_editor_camera
{
inline bool viewport_available(bool foreground,bool hovered,bool active,bool typing,bool pointer_owned)
{return foreground&&!hovered&&!active&&!typing&&!pointer_owned;}
enum class Motion { none, raw_look, look, pan };
struct Input
{
    bool owned=false, allowed=false, boost=false;
    Motion motion=Motion::none;
    float x=0,y=0,forward=0,strafe=0,vertical=0,pan_metres_per_pixel=0;
    std::uint32_t epoch=0;
    std::uint64_t focus=0,time_ms=0;
};

// ReShade blocks native input while markers need a cursor. Copy only camera
// intent across that boundary; engine calls and camera writes stay on their
// existing game callback. Motion drains once; held keys expire after 250 ms.
class Channel
{
public:
    void publish(Input input)
    {
        std::lock_guard lock(mutex_);
        const bool continuous=input_.owned && input_.allowed && input.allowed && input.owned &&
            input.epoch==input_.epoch && input.focus==input_.focus && input.motion==input_.motion &&
            input.time_ms>=input_.time_ms && input.time_ms-input_.time_ms<=250;
        if(!valid(input)){input.allowed=false;input.x=input.y=0;}
        else if(continuous)
        {input.x=std::clamp(input.x+input_.x,-4096.0f,4096.0f);input.y=std::clamp(input.y+input_.y,-4096.0f,4096.0f);}
        else input.x=input.y=0; // No delta from before a grab/focus transition.
        input_=input;
    }
    Input consume(std::uint64_t now,std::uint64_t focus,std::uint32_t epoch)
    {
        std::lock_guard lock(mutex_);
        Input result=input_;
        input_.x=input_.y=0;
        if(!result.allowed || now<result.time_ms || now-result.time_ms>250 ||
            focus!=result.focus || epoch!=result.epoch)
        {result.allowed=false;result.motion=Motion::none;result.x=result.y=0;result.forward=result.strafe=result.vertical=0;}
        return result;
    }
private:
    static bool valid(const Input &i)
    {
        return std::isfinite(i.x)&&std::isfinite(i.y)&&std::abs(i.x)<=4096&&std::abs(i.y)<=4096&&
            std::isfinite(i.forward)&&std::abs(i.forward)<=1&&std::isfinite(i.strafe)&&std::abs(i.strafe)<=1&&
            std::isfinite(i.vertical)&&std::abs(i.vertical)<=1&&std::isfinite(i.pan_metres_per_pixel)&&
            i.pan_metres_per_pixel>=0&&i.pan_metres_per_pixel<=1;
    }
    std::mutex mutex_;
    Input input_{};
};
}
