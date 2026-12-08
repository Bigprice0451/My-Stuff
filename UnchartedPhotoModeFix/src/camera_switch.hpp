#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace camera_switch
{
inline constexpr double blend_seconds=.65;
inline constexpr std::array<int,3> durations{10,15,30};
inline bool valid_key(int key) {return key>0&&key<255&&key!=3;}
inline int duration(int seconds) {return std::find(durations.begin(),durations.end(),seconds)!=durations.end()?seconds:10;}
struct Settings {int key='L';bool timed=true;int seconds=10;};

class CutsceneHold
{
    bool down_=false,tracking_=false;
    double began_=0;
    float weight_=0;
public:
    float weight() const {return weight_;}
    void update(double now,bool allowed,bool cinematic,bool down)
    {
        if(!allowed||!cinematic){tracking_=false;weight_=0;down_=down;return;}
        if(!down){tracking_=false;weight_=0;down_=false;return;}
        if(!down_){tracking_=true;began_=now;}
        down_=true;
        if(!tracking_)return; // A held exploration key cannot arm on cutscene entry.
        const double t=std::clamp((now-began_-1.7)/.30,0.,1.);
        weight_=static_cast<float>(t*t*(3-2*t));
    }
};

class BindingCapture
{
    bool active_=false,armed_=false;
public:
    bool active() const {return active_;}
    void begin() {active_=true;armed_=false;}
    void cancel() {active_=false;armed_=false;}
    template<class Down> int poll(bool allowed,Down down)
    {
        if(!active_)return 0;
        if(!allowed){cancel();return 0;}
        int pressed=0;
        for(int key=1;key<255;++key)if(valid_key(key)&&down(key)){pressed=key;break;}
        if(!pressed){armed_=true;return 0;}
        if(!armed_)return 0;
        cancel();return pressed;
    }
};

// One render-thread owner. Native callbacks consume only the published weight.
// Holding a key, returning focus with it held, and rebinding cannot repeat it.
class Toggle
{
public:
    bool standard() const noexcept {return standard_;}
    float weight() const noexcept {return weight_;}
    double remaining(double now) const noexcept {return deadline_>0?std::max(0.,deadline_-now):0.;}
    void suppress() noexcept {released_=false;}
    void update(double now,bool allowed,bool down,const Settings &settings) noexcept
    {update(now,allowed,down,settings,[]{return false;});}
    template<class Route> void update(double now,bool allowed,bool down,const Settings &settings,Route route) noexcept
    {
        if(!std::isfinite(now))return;
        advance(now);
        if(!settings.timed)deadline_=0;
        if(deadline_>0&&now>=deadline_)select(false,now,settings);
        if(!allowed){released_=false;return;}
        if(!down){released_=true;return;}
        if(released_)
        {
            released_=false;
            if(now<next_press_)return;
            next_press_=now+.35; // Debounce repeated taps; never queue a later action.
            if(!route())select(!standard_,now,settings);
        }
    }
private:
    bool standard_=false,released_=false;
    float weight_=1,from_=1,to_=1;
    double began_=0,deadline_=0,next_press_=0;
    void advance(double now) noexcept
    {
        const double t=std::clamp((now-began_)/blend_seconds,0.,1.);
        weight_=t>=1?to_:from_+(to_-from_)*static_cast<float>(t*t*(3-2*t));
    }
    void select(bool standard,double now,const Settings &settings) noexcept
    {
        standard_=standard;from_=weight_;to_=standard?0.f:1.f;began_=now;
        deadline_=standard&&settings.timed?now+duration(settings.seconds):0;
    }
};

// Exact endpoint copies preserve the established view bit for bit at weight 1.
inline void blend_point(float *custom,const float *native,float weight) noexcept
{
    if(weight>=1)return;
    for(unsigned i=0;i<3;++i)custom[i]=weight<=0?native[i]:native[i]+(custom[i]-native[i])*weight;
}
}
