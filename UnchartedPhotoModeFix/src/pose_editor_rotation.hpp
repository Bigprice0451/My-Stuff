#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include "free_camera_math.hpp"
#include "pose_editor_rig.generated.hpp"

namespace pose_editor
{
enum class EditStatus : std::uint8_t { okay,invalid_request,unsupported_joint,rotation_limit,invalid_rotation,pin_conflict };
inline const char *edit_status_text(EditStatus status)
{
    switch(status)
    {
    case EditStatus::okay:return "";
    case EditStatus::invalid_request:return "The pose changed before this edit could be applied.";
    case EditStatus::unsupported_joint:return "This helper has no independent rotation controls.";
    case EditStatus::rotation_limit:return "Joint limit reached. Move back toward the supported range.";
    case EditStatus::invalid_rotation:return "This rotation could not be evaluated safely.";
    case EditStatus::pin_conflict:return "A locked point cannot stay in place with this edit. Move back or unlock that point.";
    }
    return "The edit was not applied.";
}
struct RotationView { bool available=false,supported=false;std::array<float,3> degrees{}; };
struct LimitResult
{
    EditStatus status=EditStatus::okay;
    std::uint16_t input=std::numeric_limits<std::uint16_t>::max();
    std::uint8_t axis=3;
    explicit operator bool()const{return status==EditStatus::okay;}
};

namespace joint_rotation
{
using Q=free_camera::Quaternion;
using Angles=std::array<double,3>;
inline constexpr double radians=3.14159265358979323846/180.0;
// Roundoff allowance in decoded degrees, not extra anatomical travel.
inline constexpr double tolerance=.005;
inline Q conjugate(Q q){return {-q.x,-q.y,-q.z,q.w};}
inline Q quaternion(const std::array<float,4> &q){return {q[0],q[1],q[2],q[3]};}
inline const rig::RotationControl *control(std::uint16_t input)
{
    const auto found=std::lower_bound(rig::rotation_controls.begin(),rig::rotation_controls.end(),input,
        [](const auto &entry,std::uint16_t value){return entry.input<value;});
    return found!=rig::rotation_controls.end()&&found->input==input?&*found:nullptr;
}
inline double wrap(double value){return value-360.0*std::floor((value+180.0)/360.0);}
inline double excursion(double value,const rig::AxisLimit &limit)
{
    return limit.clamped?std::max({double(limit.minimum)-value,0.0,value-double(limit.maximum)}):0.0;
}
inline Q axis_rotation(unsigned axis,double degrees)
{
    const double h=degrees*radians*.5;Q q{0,0,0,static_cast<float>(std::cos(h))};
    if(axis==0)q.x=static_cast<float>(std::sin(h));
    else if(axis==1)q.y=static_cast<float>(std::sin(h));else q.z=static_cast<float>(std::sin(h));
    return q;
}
inline Q euler(const Angles &degrees,const std::array<std::uint8_t,3> &order)
{
    Q q{0,0,0,1};
    for(const auto axis:order)q=free_camera::multiply(axis_rotation(axis,degrees[axis]),q);
    return free_camera::normalized(q);
}
inline Q to_native(const rig::RotationControl &c,const Angles &degrees)
{
    return free_camera::normalized(free_camera::multiply(free_camera::multiply(quaternion(c.left),
        euler(degrees,c.order)),quaternion(c.right)));
}
inline bool valid(Q q)
{
    const double n=double(q.x)*q.x+double(q.y)*q.y+double(q.z)*q.z+double(q.w)*q.w;
    return std::isfinite(n)&&std::abs(n-1.0)<.001;
}
inline bool decode(const rig::RotationControl &c,Q native,Angles &out,const Angles *reference=nullptr)
{
    if(!c.supported||!valid(native))return false;
    const auto q=free_camera::normalized(free_camera::multiply(free_camera::multiply(conjugate(quaternion(c.left)),native),
        conjugate(quaternion(c.right))));
    // Normalize in double before constructing the matrix. A float norm error
    // becomes a large Euler error near +/-90 degrees even for a valid q.
    const double n=std::sqrt(double(q.x)*q.x+double(q.y)*q.y+double(q.z)*q.z+double(q.w)*q.w);
    const double x=q.x/n,y=q.y/n,z=q.z/n,w=q.w/n;
    const double m[3][3]={{1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)},
        {2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)},
        {2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)}};
    const unsigned i=c.order[0],j=c.order[1],k=c.order[2];
    const int parity=(j==(i+1)%3)?1:-1;
    const double cy=std::hypot(m[i][i],m[j][i]);
    Angles first{};
    first[j]=parity*std::atan2(-m[k][i],cy)/radians;
    first[i]=parity*std::atan2(cy>1e-6?m[k][j]:-m[j][k],cy>1e-6?m[k][k]:m[j][j])/radians;
    first[k]=cy>1e-6?parity*std::atan2(m[j][i],m[i][i])/radians:0;
    Angles alternate=first;alternate[i]+=180;alternate[j]=180-first[j];alternate[k]+=180;
    double best=std::numeric_limits<double>::infinity();
    auto consider=[&](Angles candidate)
    {
        double score=0;
        for(unsigned axis=0;axis<3;++axis)
        {
            candidate[axis]=reference?(*reference)[axis]+wrap(candidate[axis]-(*reference)[axis]):wrap(candidate[axis]);
            const double delta=reference?candidate[axis]-(*reference)[axis]:excursion(candidate[axis],c.axes[axis]);
            score+=delta*delta;
            if(!reference)score+=candidate[axis]*candidate[axis]*1e-8;
        }
        const auto restored=euler(candidate,c.order);
        const double dot=double(q.x)*restored.x+double(q.y)*restored.y+double(q.z)*restored.z+double(q.w)*restored.w;
        if(!std::isfinite(score)||std::abs(dot)<1-1e-6)return;
        if(score<best){best=score;out=candidate;}
    };
    consider(first);consider(alternate);
    if(cy<=1e-6)
    {
        // At gimbal lock the first/last angles are coupled. Continue from the
        // previous last angle when editing; otherwise try finite rig anchors.
        const auto &limit=c.axes[k];
        const std::array<double,5> anchors{reference?(*reference)[k]:0.0,limit.minimum,limit.maximum,
            (double(limit.minimum)+limit.maximum)*.5,std::clamp(0.0,double(limit.minimum),double(limit.maximum))};
        for(double last:anchors)
        {
            auto candidate=first;candidate[k]=last;
            const auto one=free_camera::multiply(conjugate(axis_rotation(j,candidate[j])),
                free_camera::multiply(conjugate(axis_rotation(k,last)),q));
            const double component=i==0?one.x:i==1?one.y:one.z;
            candidate[i]=2*std::atan2(component,double(one.w))/radians;consider(candidate);
        }
    }
    return std::isfinite(best);
}
inline LimitResult permits(const rig::RotationControl &c,const Angles &before,const Angles &after)
{
    for(unsigned axis=0;axis<3;++axis)
    {
        if(!std::isfinite(after[axis]))return {EditStatus::invalid_rotation,c.input,static_cast<std::uint8_t>(axis)};
        if(excursion(after[axis],c.axes[axis])>std::max(excursion(before[axis],c.axes[axis]),tolerance))
            return {EditStatus::rotation_limit,c.input,static_cast<std::uint8_t>(axis)};
    }
    return {};
}
inline LimitResult permits(std::uint16_t input,Q before,Q after)
{
    const auto *c=control(input);
    if(!c||!c->supported)return {EditStatus::unsupported_joint,input,3};
    Angles a{},b{};
    if(!decode(*c,before,a)||!decode(*c,after,b,&a))return {EditStatus::invalid_rotation,input,3};
    return permits(*c,a,b);
}
}

struct AxisRange
{
    float minimum=0,maximum=0;bool enabled=true;
    bool operator==(const AxisRange &) const=default;
};
struct JointLimits
{
    bool enabled=true;std::array<AxisRange,3> axes{};
    bool operator==(const JointLimits &) const=default;
};
// Session editing policy, separate from immutable source channels and saved
// articulation. Every solver consumes this same policy for the joints it edits.
class LimitProfile
{
public:
    LimitProfile()
    {for(std::size_t i=0;i<settings_.size();++i)settings_[i]=defaults(rig::rotation_controls[i]);}
    static JointLimits defaults(const rig::RotationControl &c)
    {
        JointLimits out;
        for(unsigned a=0;a<3;++a)out.axes[a]={c.axes[a].minimum,c.axes[a].maximum,c.axes[a].clamped};
        return out;
    }
    std::optional<JointLimits> get(std::uint16_t input) const
    {
        const auto *c=joint_rotation::control(input);
        if(!c||!c->supported)return std::nullopt;
        return settings_[c-rig::rotation_controls.data()];
    }
    bool set(std::uint16_t input,const JointLimits &value)
    {
        const auto *c=joint_rotation::control(input);
        if(!c||!c->supported)return false;
        for(const auto &a:value.axes)
            if(!std::isfinite(a.minimum)||!std::isfinite(a.maximum)||a.minimum>a.maximum||
                std::abs(a.minimum)>360000||std::abs(a.maximum)>360000)return false;
        settings_[c-rig::rotation_controls.data()]=value;return true;
    }
    std::optional<rig::RotationControl> control(std::uint16_t input) const
    {
        const auto value=get(input);if(!value)return std::nullopt;
        auto result=*joint_rotation::control(input);
        for(unsigned a=0;a<3;++a)
        {
            auto &out=result.axes[a];const auto &range=value->axes[a];
            out.visible=out.visible||!value->enabled||range.minimum!=out.minimum||range.maximum!=out.maximum||range.enabled!=out.clamped;
            out.minimum=range.minimum;out.maximum=range.maximum;out.clamped=value->enabled&&range.enabled;
        }
        return result;
    }
private:
    std::array<JointLimits,rig::rotation_controls.size()> settings_{};
};
inline std::optional<rig::RotationControl> effective_control(std::uint16_t input,const LimitProfile *profile=nullptr)
{
    if(profile)return profile->control(input);
    const auto *control=joint_rotation::control(input);
    if(!control||!control->supported)return std::nullopt;
    return *control;
}
}
