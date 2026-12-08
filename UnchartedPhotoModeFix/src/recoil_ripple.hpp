#pragma once
#include "uhs_body_motion.hpp"

namespace chloe {
struct RippleSample {
    double lift{}, upper{}, lower{};
};

inline RippleSample sample_ripple(double age)
{
    if (!(age>0 && age<.42)) return {};
#ifdef CHLOE_AC_RECOIL
    static constexpr RippleSample samples[] = {
#include "../build/recoil_ripple.inc"
    };
    static_assert(std::size(samples)==43);
    const double sample=age*100;
    const auto index=std::min(static_cast<size_t>(sample),std::size(samples)-2);
    const auto &a=samples[index], &b=samples[index+1];
    const double t=sample-index;
    return {std::lerp(a.lift,b.lift,t),std::lerp(a.upper,b.upper,t),std::lerp(a.lower,b.lower,t)};
#else
    // Source-only builds use a damped kick and two short travelling lobes.
    auto lobe=[age](double start,double width,double amplitude) {
        const double t=(age-start)/width;
        if (t<=0 || t>=1) return 0.;
        const double s=std::sin(3.141592653589793*t);
        return amplitude*s*s;
    };
    return {.10*std::exp(-age*13.)*std::sin(age*34.)*std::min(1.,(.42-age)/.04),
            lobe(.03,.18,.033),lobe(.115,.17,.030)};
#endif
}

inline Vec3 cross(Vec3 a,Vec3 b)
{ return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }

struct HipFrame {
    Vec3 side{},up{},back{};
    bool valid() const {return up.dot(up)>.99;}

    static HipFrame from(Vec3 hip_axis,Vec3 torso) {
        const double width=hip_axis.length();
        if (!std::isfinite(width) || width<.03) return {};
        const Vec3 side=hip_axis*(1/width);
        Vec3 up=torso-side*side.dot(torso);
        const double height=up.length();
        if (!std::isfinite(height) || height<.10) return {};
        up=up*(1/height);
        return {side,up,cross(up,side)};
    }
};

struct RipplePose {
    double lift{};
    // Components along the hip line (x) and anatomically rearward (z).
    Vec3 upper{},lower{};
    double inward{};
};

class RecoilRipples {
    struct Pulse { double start{}, strength{}; Vec3 heading{}; };
    std::array<Pulse,6> pulses_{};
    size_t next_{};
    double last_=-1;
    bool armed_=true;
public:
    void sample(Vec3 before,Vec3 after,double dt,double now,const HipFrame &hips)
    {
        if (!hips.valid() || !(dt>0 && dt<=.10)) return;
        const double speed=(before.length()-after.length())/dt;
        if (speed<.09) armed_=true;
        // A quick contraction toward the chest is the kick. Extension is the
        // recovery stroke. An equip change or bringing the hands together
        // must not count as another discharge.
        if (!armed_ || speed<.24 || after.length()<.16 || now-last_<.07) return;
        // Keep the shot's heading relative to Chloe at its onset. The grip
        // moves toward her chest during recoil. Its horizontal component
        // determines the direction of the initial kick and travelling bulge.
        auto planar=[&hips](Vec3 v) { return Vec3{v.dot(hips.side),0,v.dot(hips.back)}; };
        const Vec3 kick=planar(after-before);
        const Vec3 toward_chest=planar(before*(-1));
        Vec3 heading{0,0,1};
        if (toward_chest.length()>.035) heading=toward_chest*(1/toward_chest.length());
        if (kick.length()>.001 && kick.dot(heading)>0) {
            heading=heading*.30+kick*(.70/kick.length());
            heading=heading*(1/heading.length());
        }
        pulses_[next_]={now,std::clamp(speed/.65,.45,1.),heading};
        next_=(next_+1)%pulses_.size();
        last_=now;
        armed_=false;
    }
    RipplePose pose(double now,int intensity) const
    {
        if (intensity<=0 || now-last_>=.42) return {};
        RipplePose sum{};
        for (const auto &p:pulses_) {
            if (p.strength==0) continue;
            const auto s=sample_ripple(now-p.start);
            sum.lift+=p.strength*.16*s.lift;
            // Clip 17 drives opposed medial compression then rebound. Clip 26
            // can now travel across the surface without a large vertical kick
            // hiding it. Cap the pair response independently for repeated shots.
            sum.inward+=p.strength*.54*s.lift;
            sum.upper=sum.upper+p.heading*(p.strength*(1.65*s.upper));
            sum.lower=sum.lower+p.heading*(p.strength*(1.65*s.lower));
        }
        const double scale=std::clamp(intensity,0,200)*.01;
        return {std::clamp(scale*sum.lift,-.020,.020),(sum.upper*scale).limited(.080),
                (sum.lower*scale).limited(.080),std::clamp(scale*sum.inward,-.048,.060)};
    }
};

// The retail skeleton has one rear helper per side. Translate and pitch each
// around the weighted skin center to reproduce distinct upper/lower motion.
// Applying a unit rotation preserves native scale and skinning orientation.
inline bool apply_ripple_frame(float (&joint)[16],Vec3 side,Vec3 chest_from_hips,RipplePose p,double medial_sign=0)
{
    if (p.inward==0 && p.lift==0 && p.upper.dot(p.upper)==0 && p.lower.dot(p.lower)==0) return false;
    const auto hips=HipFrame::from(side,chest_from_hips);
    if (!hips.valid()) return false;
    const auto to_model=[&hips](Vec3 v) {return hips.side*v.x+hips.back*v.z;};
    const Vec3 inward=hips.side*medial_sign;
    const Vec3 upper=to_model(p.upper)+inward*(.18*p.upper.length());
    const Vec3 lower=to_model(p.lower)+inward*(.18*p.lower.length());
    const Vec3 spread=upper-lower;
    const double distance=spread.length();
    const Vec3 axis=distance>1e-9 ? cross(hips.up,spread)*(1/distance) : hips.side;
    const double angle=std::atan2(distance,.14);
    const double s=std::sin(angle),c=std::cos(angle);
    auto rotate=[&](Vec3 v) { return v*c+cross(axis,v)*s+axis*(axis.dot(v)*(1-c)); };
    const Vec3 pivot=hips.up*(-.03)+hips.back*.084;
    const double squeeze=std::clamp(p.inward,-side.length()*.18,side.length()*.26);
    const Vec3 translation=hips.up*p.lift+inward*squeeze+(upper+lower)*.5+pivot-rotate(pivot);
    for (unsigned i=0;i<3;++i) {
        const Vec3 col=rotate({joint[i],joint[4+i],joint[8+i]});
        joint[i]=static_cast<float>(col.x);
        joint[4+i]=static_cast<float>(col.y);
        joint[8+i]=static_cast<float>(col.z);
    }
    joint[3]+=static_cast<float>(translation.x);
    joint[7]+=static_cast<float>(translation.y);
    joint[11]+=static_cast<float>(translation.z);
    return true;
}
}

