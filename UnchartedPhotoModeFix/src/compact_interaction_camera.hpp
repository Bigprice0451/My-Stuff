#pragma once
#include "interaction_camera.hpp"

namespace interaction_camera
{
// One similarity transform for BOTH native curves, around the unmodified body
// focus. Shorten the orbit rather than moving its collision pivot into a wall.
// All hypothetical arcs see the same transform, including inverse-arc queries.
class CompactOrbit
{
public:
    void reset() noexcept { *this={}; }
    bool active() const noexcept { return engaged_||weight_>0; }
    bool needs_reference(const Observation &value,bool requested) const noexcept
    {
        return requested&&(!active()||kind_!=value.kind||owner_!=owner_identity(value)||generation_!=value.generation);
    }
    void update(const Observation &value,bool requested,double seconds,const Vector &focus,
                const Vector &back,const Framing &reference,const Framing *temporary_view=nullptr) noexcept
    {
        const auto owner=owner_identity(value);
        if(!owner||!std::isfinite(seconds)){reset();return;}
        if(owner_&&(owner_!=owner||generation_!=value.generation))reset();
        const bool enabled=requested&&(value.kind==Kind::map_writing||temporary_view);
        if(needs_reference(value,enabled))
        {
            reset();
            const auto profile=temporary_view?*temporary_view:framing(value.kind,Side::chloe_left);
            const auto &root=value.root;
            auto world=[&](const Vector &p){return Vector{root[12]+p[0]*root[0]+p[2]*root[8],
                root[13]+p[1],root[14]+p[0]*root[2]+p[2]*root[10],1};};
            const auto desired_eye=world(profile.eye),desired_target=world(profile.target);
            Vector native_ray{},desired_ray{};
            for(unsigned i=0;i<3;++i)
            {
                if(!std::isfinite(focus[i])||!std::isfinite(reference.eye[i])||!std::isfinite(reference.target[i]))return;
                native_ray[i]=reference.target[i]-reference.eye[i];
                desired_ray[i]=desired_target[i]-desired_eye[i];
            }
            const float native_radius=std::hypot(native_ray[0],native_ray[2]);
            const float desired_radius=std::hypot(desired_ray[0],desired_ray[2]);
            const float native_length=std::hypot(native_radius,native_ray[1]);
            if(native_radius<.1f||native_length<.25f||native_length>20.f)return;
            scale_=std::clamp(std::hypot(desired_radius,desired_ray[1])/native_length,.15f,1.f);
            pitch_=std::atan2(desired_ray[1],desired_radius)-std::atan2(native_ray[1],native_radius);
            yaw_=std::atan2(-desired_ray[0],-desired_ray[2])-std::atan2(back[0],back[2]);
            Vector transformed=reference.eye;
            if(!transform(transformed,focus,back))return;
            const float angle=std::atan2(back[0],back[2])+yaw_;
            const Vector orbit{std::sin(angle),0,std::cos(angle),0};
            const float dx=desired_eye[0]-transformed[0],dz=desired_eye[2]-transformed[2];
            offset_={-orbit[2]*dx+orbit[0]*dz,desired_eye[1]-transformed[1],orbit[0]*dx+orbit[2]*dz,0};
            // A close composition may shift the curves modestly around the body,
            // but must not reconstruct the old multi-metre translated pivot.
            if(std::hypot(offset_[0],offset_[2])>1.f||std::abs(offset_[1])>2.f){reset();return;}
            kind_=value.kind;
        }
        const double dt=has_time_?std::clamp(seconds-last_time_,0.,.10):0.;
        has_time_=true;last_time_=seconds;owner_=owner;generation_=value.generation;
        engaged_=enabled;
        // The accepted map composition stays identical. Only its blend takes
        // a little longer; never filter the collision result or the user's pan.
        const float duration=enabled?.40f:.55f;
        weight_=std::clamp(weight_+static_cast<float>(dt)*(enabled?1.f:-1.f)/duration,0.f,1.f);
    }
    bool apply(Vector &point,const Vector &focus,const Vector &back) const noexcept
    {
        if(weight_<=0)return false;
        Vector desired=point;
        if(!transform(desired,focus,back))return false;
        const float amount=weight_*weight_*(3.f-2.f*weight_);
        for(unsigned i=0;i<3;++i)point[i]+=(desired[i]-point[i])*amount;
        return true;
    }
private:
    bool transform(Vector &point,const Vector &focus,const Vector &back) const noexcept
    {
        const float length=std::hypot(back[0],back[2]);
        if(!std::isfinite(length)||length<.9f||length>1.1f)return false;
        for(unsigned i=0;i<3;++i)if(!std::isfinite(point[i])||!std::isfinite(focus[i]))return false;
        const float bx=back[0]/length,bz=back[2]/length;
        const float dx=point[0]-focus[0],dy=point[1]-focus[1],dz=point[2]-focus[2];
        const float lateral=(-bz*dx+bx*dz)*scale_;
        const float radial=(bx*dx+bz*dz)*scale_,height=dy*scale_;
        const float distance=radial*std::cos(pitch_)+height*std::sin(pitch_)+offset_[2];
        const float y=height*std::cos(pitch_)-radial*std::sin(pitch_)+offset_[1];
        const float angle=std::atan2(bx,bz)+yaw_,x=std::sin(angle),z=std::cos(angle);
        point[0]=focus[0]+x*distance-z*(lateral+offset_[0]);
        point[1]=focus[1]+y;
        point[2]=focus[2]+z*distance+x*(lateral+offset_[0]);
        return true;
    }
    Vector offset_{};
    std::uintptr_t owner_=0;std::uint32_t generation_=0;
    Kind kind_=Kind::none;
    float scale_=1,pitch_=0,yaw_=0,weight_=0;
    double last_time_=0;
    bool engaged_=false,has_time_=false;
};
}
