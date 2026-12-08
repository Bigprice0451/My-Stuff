#pragma once

#include "photo_playback_state.hpp"
#include <algorithm>
#include <cmath>

namespace cinematic_rewind_input
{
struct Input
{
    std::uint64_t epoch=0;
    double now=0;
    bool active=false,controls_allowed=false,tab_down=false,space_down=false;
    bool playing=false,frozen=false,can_reverse=false,pending=false,failed=false;
};
struct Action
{
    bool pause=false,allow_space=true,cancel=false;
    float seek_seconds=0;
};

// Pure keyboard/time policy. Actual scene bounds, native ownership and job
// completion remain the rewind client's responsibility. Releasing Tab freezes
// the chosen frame; Space during reverse stops rather than resuming it.
class Policy
{
public:
    Action update(const Input &input)
    {
        Action action;
        const bool same_epoch=input.epoch&&input.epoch==epoch_;
        const double elapsed=same_epoch&&std::isfinite(input.now)&&std::isfinite(previous_)&&input.now>=previous_
            ?std::min(input.now-previous_,maximum_backlog):0;
        previous_=input.now;epoch_=input.epoch;
        if(!same_epoch){tab_.update(false,false,false);space_.update(false,false,false);}
        const bool allowed=input.active&&input.epoch&&input.controls_allowed&&std::isfinite(input.now);
        const bool tab_pressed=tab_.update(allowed,allowed,input.tab_down);
        const bool space_pressed=space_.update(allowed,allowed,input.space_down);
        if(!allowed||!same_epoch)
        {
            action.cancel=holding_;holding_=false;accumulated_=0;
            action.allow_space=!input.pending;
            return action;
        }
        if((holding_&&(!input.tab_down||input.failed||!input.can_reverse)) ||
            (space_pressed&&(holding_||input.pending)))
        {
            action.cancel=holding_||input.pending;
            action.allow_space=false;
            holding_=false;accumulated_=0;
            return action;
        }
        if(tab_pressed&&input.can_reverse&&!input.pending&&!input.failed&&!input.space_down)
        {
            holding_=true;
            // One frame is available immediately after the native pause is
            // acquired. Later work is bounded real elapsed time, never a queue
            // of keys or a large catch-up jump after focus/frame stalls.
            accumulated_=sample_interval;
        }
        action.allow_space=!holding_&&!input.pending;
        if(!holding_)return action;
        action.pause=input.playing;
        if(!input.frozen)return action;
        accumulated_=std::min(accumulated_+elapsed,maximum_backlog);
        if(!input.pending&&accumulated_>=sample_interval)
        {
            action.seek_seconds=static_cast<float>(accumulated_);
            accumulated_=0;
        }
        return action;
    }

    void invalidate()
    {
        tab_.update(false,false,false);space_.update(false,false,false);
        holding_=false;accumulated_=0;epoch_=0;
    }
    bool holding()const{return holding_;}

private:
    static constexpr double sample_interval=1.0/30.0,maximum_backlog=0.1;
    photo_playback::FreshKeyPress tab_,space_;
    std::uint64_t epoch_=0;
    double previous_=0,accumulated_=0;
    bool holding_=false;
};
}
