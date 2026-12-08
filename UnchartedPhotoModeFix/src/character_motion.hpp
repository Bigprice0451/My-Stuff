#pragma once
#include "recoil_ripple.hpp"
#include "cloth_pose_math.hpp"
#include <cstdint>

namespace chloe
{
// These are named output joints in segment zero of the retail Chloe hierarchy.
// Upper-leg rear helpers have local weights on the back of the standard trousers.
inline constexpr std::array<unsigned, 4> motion_joints{49, 50, 118, 98};

class CharacterMotion
{
    BodyMotion solver_;
    RecoilRipples ripples_;
    Regions offsets_{};
    std::uintptr_t actor_data_{};
    std::uint32_t generation_{};
    std::uint64_t frame_{};
    double time_{};
    Vec3 previous_grip_{}, fast_grip_motion_{};
    bool grip_primed_{};

    // Filter the solved weapon attachment relative to the chest. A shot
    // moves it even while the player's feet and hips are stationary. Slow
    // changes of aim decay out without leaving the pelvis displaced.
    Vec3 recoil_drive(const Vec3 *grip, double dt,double now,const HipFrame &hips)
    {
        if (!grip || !grip->finite()) { grip_primed_=false; fast_grip_motion_={}; return {}; }
        const Vec3 before=previous_grip_;
        const Vec3 step=*grip-before;
        previous_grip_=*grip;
        if (!grip_primed_ || step.length()>.15) { fast_grip_motion_={}; ripples_={}; }
        else if (dt>0) {
            // Integrate a linear grip movement through the decay filter over
            // the frame so the same recoil travels consistently at 30-120 Hz.
            ripples_.sample(before,*grip,dt,now,hips);
            const double interval=dt/.055;
            const double lost=-std::expm1(-interval);
            fast_grip_motion_=fast_grip_motion_*(1-lost)+step*(lost/interval);
        }
        grip_primed_=true;
        return fast_grip_motion_.limited(.055)*.32;
    }

    static Vec3 rotate(const cloth_pose::Affine &transform, Vec3 p)
    {
        const auto &m = transform.values;
        return {m[0]*p.x + m[1]*p.y + m[2]*p.z, m[4]*p.x + m[5]*p.y + m[6]*p.z,
                m[8]*p.x + m[9]*p.y + m[10]*p.z};
    }

public:
    void reset() { *this = {}; }
    RipplePose ripple_pose(int intensity) const { return ripples_.pose(time_,intensity); }

    // Called with fresh model-space positions after the engine solves segment zero.
    // A second evaluation in a presented frame receives the same world-space
    // displacement without integrating the spring a second time.
    bool apply(std::uintptr_t data, std::uint32_t generation, std::uint64_t frame, double now,
               const std::array<float,16> &root, Regions &positions, int intensity_percent=100, const Vec3 *grip_from_chest=nullptr,
               const Vec3 *chest_from_hips=nullptr)
    {
        if (!data || !generation || !frame || !std::isfinite(now)) return false;
        cloth_pose::Affine world, inverse;
        for (unsigned row=0; row<3; ++row)
            for (unsigned col=0; col<4; ++col)
                world.values[row*4+col] = root[col*4+row];
        const cloth_pose::Affine identity{{1,0,0,0, 0,1,0,0, 0,0,1,0}};
        // Invert only the linear part. Large world translations should not
        // reduce precision in the centimetre-scale displacement.
        const Vec3 origin{world.values[3],world.values[7],world.values[11]};
        world.values[3]=world.values[7]=world.values[11]=0;
        if (!origin.finite() || !cloth_pose::relative_affine(world,identity,inverse)) return false;
        Regions anchors{};
        for (size_t i=0; i<anchors.size(); ++i)
        {
            anchors[i] = rotate(world,positions[i])+origin;
            if (!anchors[i].finite()) return false;
        }

        if (data!=actor_data_ || generation!=generation_ || now<time_ || now-time_>.25)
            reset();
        if (frame!=frame_)
        {
            const double delta = frame_ ? now-time_ : 1.0/60.0;
            const auto spine=chest_from_hips ? *chest_from_hips : (positions[0]+positions[1]-positions[2]-positions[3])*.5;
            const auto hips=HipFrame::from(positions[2]-positions[3],spine);
            const auto recoil=rotate(world,recoil_drive(grip_from_chest,delta,now,hips));
            anchors[2]=anchors[2]+recoil;
            anchors[3]=anchors[3]+recoil;
            // The rear helpers inherit opposing leg swings. Use hip-center
            // acceleration for gait, retaining a little local asymmetry.
            const auto middle=(anchors[2]+anchors[3])*.5;
            for(size_t i=2;i<4;++i) anchors[i]=middle+(anchors[i]-middle)*.22;
            auto desired=solver_.advance(true,anchors,delta);
            const double blend=-std::expm1(-delta/.068);
            for(size_t i=0;i<4;++i) {
                if(i<2) offsets_[i]=desired[i];
                else offsets_[i]=offsets_[i]+(desired[i]*.38-offsets_[i])*blend;
            }
            frame_=frame; time_=now; actor_data_=data; generation_=generation;
        }
        const double scale = std::clamp(intensity_percent,0,200) * .01;
        for (size_t i=0; i<positions.size(); ++i)
            positions[i]=positions[i]+rotate(inverse,offsets_[i])*scale;
        return true;
    }
};
}
