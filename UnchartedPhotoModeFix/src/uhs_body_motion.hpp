#pragma once

#include <algorithm>
#include <array>
#include <cmath>

// UHS secondary_motion_solver.gd, ordinary locomotion with default tuning.
// Pass world-space anchors in metres, Y up, once per new animation sample.
namespace chloe {
struct Vec3 {
    double x{}, y{}, z{};
    Vec3 operator+(Vec3 b) const { return {x+b.x,y+b.y,z+b.z}; }
    Vec3 operator-(Vec3 b) const { return {x-b.x,y-b.y,z-b.z}; }
    Vec3 operator*(double k) const { return {x*k,y*k,z*k}; }
    double dot(Vec3 b) const { return x*b.x+y*b.y+z*b.z; }
    double length() const { return std::sqrt(dot(*this)); }
    bool finite() const { return std::isfinite(x)&&std::isfinite(y)&&std::isfinite(z); }
    Vec3 limited(double maximum) const {
        const double size=length();
        return size>maximum ? *this*(maximum/size) : *this;
    }
};

// The order is left breast, right breast, left glute, right glute.
using Regions=std::array<Vec3,4>;
class BodyMotion {
    struct Spring {
        Vec3 anchor, anchor_velocity, acceleration, offset, velocity;
        bool primed{};
    };
    std::array<Spring,4> springs_{};
    static constexpr double limit(size_t region) { return region<2 ? .026 : .021; }

    void keep_pair_apart(size_t first) {
        auto &left=springs_[first], &right=springs_[first+1];
        const Vec3 rest=right.anchor-left.anchor;
        const double gap=rest.length();
        if(gap<=.00001) return;
        const Vec3 direction=rest*(1/gap);
        const double separation=(rest+right.offset-left.offset).dot(direction);
        const double correction=(gap*.90-separation)*.5;
        if(correction<=0) return;
        left.offset=(left.offset-direction*correction).limited(limit(first));
        right.offset=(right.offset+direction*correction).limited(limit(first));
        left.velocity=left.velocity-direction*std::max(0.0,left.velocity.dot(direction));
        right.velocity=right.velocity-direction*std::min(0.0,right.velocity.dot(direction));
    }
public:
    void reset() { springs_={}; }
    Regions advance(bool enabled,const Regions &anchors,double seconds) {
        if(!enabled || !std::all_of(anchors.begin(),anchors.end(),[](Vec3 v){return v.finite();})) {
            reset();
            return {};
        }
        if(std::isfinite(seconds) && seconds>0) {
            const double dt=std::clamp(seconds,.0001,.1);
            const int steps=static_cast<int>(std::ceil(dt*240));
            const double step=dt/steps;
            for(size_t i=0;i<springs_.size();++i) {
                Spring &s=springs_[i];
                const Vec3 travel=anchors[i]-s.anchor;
                if(!s.primed || travel.length()>.18) {
                    s={};
                    s.anchor=anchors[i];
                    s.primed=true;
                    continue;
                }
                const Vec3 velocity=travel*(1/dt);
                const Vec3 acceleration=((velocity-s.anchor_velocity)*(1/dt)).limited(85);
                s.acceleration=s.acceleration+(acceleration-s.acceleration)*(1-std::exp(-dt/.03));
                s.anchor=anchors[i];
                s.anchor_velocity=velocity;
                const Vec3 force=s.acceleration*(-.72)+Vec3{0,-.22,0};
                const double stiffness=i<2 ? 62 : 76;
                const double damping=i<2 ? 11 : 12.5;
                const double decay=std::exp(-damping*step);
                for(int n=0;n<steps;++n) {
                    s.velocity=(s.velocity+(force-s.offset*stiffness)*step)*decay;
                    s.offset=s.offset+s.velocity*step;
                    const double size=s.offset.length();
                    if(size>limit(i)) {
                        const Vec3 outward=s.offset*(1/size);
                        s.offset=outward*limit(i);
                        s.velocity=s.velocity-outward*std::max(0.0,s.velocity.dot(outward));
                    }
                }
            }
            keep_pair_apart(0);
            keep_pair_apart(2);
        }
        return {springs_[0].offset,springs_[1].offset,springs_[2].offset,springs_[3].offset};
    }
};
}
