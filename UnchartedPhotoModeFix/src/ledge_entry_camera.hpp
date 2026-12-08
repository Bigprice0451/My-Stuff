#pragma once
#include "lockpick_camera_profile.hpp"

namespace action_camera::ledge_entry
{
inline constexpr float pi=3.14159265358979323846f;
inline float wrap(float angle){return std::remainder(angle,2*pi);}
inline bool yaw(const Vector &v,float &out)
{
    for(float x:v)if(!std::isfinite(x))return false;
    const float length=v[0]*v[0]+v[2]*v[2];
    if(length<.8f||length>1.2f||std::abs(v[1])>.05f)return false;
    out=std::atan2(v[0],v[2]);return true;
}

// Armed by native activation only. A roll can turn the actor after Edge has
// already started, so wait for 60 ms of settled hanging orientation before
// choosing the rear hemisphere. Once chosen, the yaw offset is constant:
// subsequent manual panning cannot rearm this correction.
class Transition
{
public:
    void arm(double now){*this={};armed_=true;started_=last_=now;}
    void cancel(){*this={};}
    bool pending()const{return armed_&&!finished_;}
    float angle()const{return angle_;}
    void update(double now,bool hanging,const Vector &forward,const Vector &back)
    {
        if(!pending()||!std::isfinite(now)||now<last_)return;
        const double elapsed=now-last_;last_=now;
        if(calibrated_)
        {
            // Long pauses or stalls must not turn an entry blend into a snap.
            progress_=std::min(1.,progress_+std::min(elapsed,.05)/.45);
            const float t=static_cast<float>(progress_);
            angle_=target_*t*t*(3-2*t);finished_=progress_>=1;
            return;
        }
        if(now-started_>1.2){finished_=true;return;}
        float facing=0,native=0;
        if(!hanging||!yaw(forward,facing)||!yaw(back,native))
        {stable_=false;return;}
        if(!stable_||std::abs(wrap(facing-reference_))>.02f)
        {reference_=facing;stable_since_=now;stable_=true;return;}
        if(now-stable_since_<.06)return;
        // Correct only a front-facing entry. Already accepted rear/side grabs
        // retain their native heading and existing 11.82 degree side offset.
        if(std::cos(wrap(native-facing))<=.25f){finished_=true;return;}
        target_=wrap(facing+pi-native);calibrated_=true;
    }
    bool apply(Vector &back)const
    {
        if(angle_==0)return false;
        float ignored=0;if(!yaw(back,ignored))return false;
        const float c=std::cos(angle_),s=std::sin(angle_),x=back[0],z=back[2];
        back[0]=c*x+s*z;back[2]=-s*x+c*z;return true;
    }
private:
    bool armed_=false,finished_=false,calibrated_=false,stable_=false;
    double started_=0,last_=0,stable_since_=0,progress_=0;
    float reference_=0,target_=0,angle_=0;
};
}
