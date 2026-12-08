#pragma once
#include "camera_bookmark_session.hpp"
#include "free_camera_math.hpp"
#include "cloth_pose_math.hpp"
#include "native_photo_projection.hpp"
#include "photo_thumbnail.hpp"
#include <mutex>

namespace thumbnail_camera
{
using free_camera::Vec3;
using free_camera::Quaternion;
using cloth_pose::Affine;
enum class Kind { face, body };
enum class Status { waiting, ready, failed };
struct Subject
{
    Affine head{},chest{};
    std::array<Vec3,205> points{};
    bool valid=false;
};
inline Vec3 point(const Affine &a,Vec3 p)
{
    const auto *m=a.values;
    return {float(m[0]*p.x+m[1]*p.y+m[2]*p.z+m[3]),
        float(m[4]*p.x+m[5]*p.y+m[6]*p.z+m[7]),float(m[8]*p.x+m[9]*p.y+m[10]*p.z+m[11])};
}
inline Vec3 vector(const Affine &a,Vec3 p){return point(a,p)+point(a,{0,0,0})*-1;}
inline bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
inline Quaternion inverse(Quaternion q){return {-q.x,-q.y,-q.z,q.w};}
inline Quaternion orientation(Vec3 right,Vec3 up,Vec3 forward)
{
    // Native manual cameras have local -X screen-right and local +Z forward.
    const Affine basis{{-right.x,up.x,forward.x,0,-right.y,up.y,forward.y,0,-right.z,up.z,forward.z,0}};
    body_pose::JointParams joint{};
    if(!cloth_pose::affine_joint(basis,joint))return {0,0,0,1};
    return {joint.values[4],joint.values[5],joint.values[6],joint.values[7]};
}
inline Vec3 vec(const std::array<float,3> &p){return {p[0],p[1],p[2]};}
struct Frame
{
    camera_bookmarks::Transform manual;
    native_photo_projection::Snapshot rendered;
    photo_thumbnail::Crop crop;
    unsigned width=0,height=0;
};
inline bool frame(const Subject &subject,Kind kind,const camera_bookmarks::Transform &original,
                  const native_photo_projection::Snapshot &projection,unsigned width,unsigned height,Frame &out)
{
    if(!subject.valid||!native_photo_projection::valid(projection)||!camera_bookmarks::valid_transform(original)||
       !width||!height||width>16384||height>16384)return false;
    const auto camera_delta=vec(original.position)+vec(projection.origin)*-1;
    if(free_camera::dot(camera_delta,camera_delta)>.0001f)return false;
    const auto &anchor=kind==Kind::face?subject.head:subject.chest;
    // Chloe's validated head/chest joint basis: local -Y faces forward, +Z up.
    const Vec3 forward=free_camera::normalized(vector(anchor,{0,1,0}));
    Vec3 up=free_camera::normalized(vector(anchor,{0,0,1}));
    const Vec3 right=free_camera::normalized(free_camera::cross(forward,up));
    up=free_camera::normalized(free_camera::cross(right,forward));
    if(free_camera::dot(right,right)<.99f||free_camera::dot(up,up)<.99f)return false;
    const auto origin=point(anchor,{0,0,0});
    std::array<Vec3,205> points=subject.points;
    std::size_t count=points.size();
    float padding=.12f;
    if(kind==Kind::face)
    {
        // Metres in head space, including chin, forehead and hairline. These
        // are framing extents, never modifications to the rig or expression.
        count=0;padding=.025f;
        for(float x:{-.16f,.16f})for(float y:{-.16f,.12f})for(float z:{-.12f,.25f})
            points[count++]=point(subject.head,{x,y,z});
    }
    Vec3 low{1e9f,1e9f,1e9f},high{-1e9f,-1e9f,-1e9f};
    for(std::size_t i=0;i<count;++i)
    {
        const auto p=points[i]+origin*-1;
        if(!finite(p)||free_camera::dot(p,p)>100)return false;
        const Vec3 q{free_camera::dot(p,right),free_camera::dot(p,up),free_camera::dot(p,forward)};
        low={std::min(low.x,q.x),std::min(low.y,q.y),std::min(low.z,q.z)};
        high={std::max(high.x,q.x),std::max(high.y,q.y),std::max(high.z,q.z)};
    }
    const float aspect=kind==Kind::face?1.0f:.75f;
    const unsigned crop_h=std::min(height,unsigned(width/aspect));
    const unsigned crop_w=std::min(width,unsigned(crop_h*aspect));
    if(crop_w<16||crop_h<16)return false;
    const float tan_x=float(crop_w)/width/projection.horizontal_cotangent;
    const float tan_y=float(crop_h)/height*projection.inverse_aspect/projection.horizontal_cotangent;
    const float distance=std::max(((high.x-low.x)*.5f+padding)/tan_x,
        ((high.y-low.y)*.5f+padding)/tan_y)+(high.z-low.z)*.5f+.10f;
    if(!std::isfinite(distance)||distance<.1f||distance>200)return false;
    const auto center=origin+right*((low.x+high.x)*.5f)+up*((low.y+high.y)*.5f)+forward*((low.z+high.z)*.5f);
    const auto position=center+forward*-distance;
    const Quaternion original_q{original.quaternion[0],original.quaternion[1],original.quaternion[2],original.quaternion[3]};
    // Derive the native roll stage from the actual final camera. Compensate it
    // in our temporary quaternion; all native zoom/roll values stay untouched.
    const auto final_q=orientation(vec(projection.right),vec(projection.up),vec(projection.forward));
    const auto native_rotation=free_camera::multiply(inverse(original_q),final_q);
    const auto q=free_camera::normalized(free_camera::multiply(orientation(right,up,forward),inverse(native_rotation)));
    Frame result;result.manual=original;result.manual.position={position.x,position.y,position.z};
    result.manual.quaternion={q.x,q.y,q.z,q.w};result.rendered=projection;
    result.rendered.origin=result.manual.position;result.rendered.right={right.x,right.y,right.z};
    result.rendered.up={up.x,up.y,up.z};result.rendered.forward={forward.x,forward.y,forward.z};
    result.crop={(width-crop_w)/2,(height-crop_h)/2,crop_w,crop_h};result.width=width;result.height=height;
    out=result;return true;
}

// One bounded render-view override. The native camera's working state is never
// replaced, so success, cancellation, timeout and playback all restore it by
// simply ending the override. No disk, GPU or animation calls under this gate.
class Session
{
public:
    std::uint64_t start(const Frame &frame,std::uint64_t camera_epoch,std::uint32_t body_epoch,std::uint64_t now)
    {
        std::lock_guard lock(gate_);
        if(active_||serial_==UINT64_MAX)return 0;
        frame_=frame;camera_epoch_=camera_epoch;body_epoch_=body_epoch;deadline_=now+3000;
        active_=true;applied_=false;matching_frames_=0;return ++serial_;
    }
    bool active()const{std::lock_guard lock(gate_);return active_;}
    void cancel(std::uint64_t id=0){std::lock_guard lock(gate_);if(!id||id==serial_)active_=false;}
    bool override_view(std::uint64_t camera_epoch,std::uint32_t body_epoch,bool frozen,std::uint64_t now,
                       camera_bookmarks::Transform &out)
    {
        std::lock_guard lock(gate_);
        if(!active_)return false;
        if(!frozen||camera_epoch!=camera_epoch_||body_epoch!=body_epoch_||now>=deadline_){active_=false;return false;}
        out=frame_.manual;applied_=true;return true;
    }
    Status poll(std::uint64_t id,const native_photo_projection::Snapshot &actual,unsigned width,unsigned height,std::uint64_t now)
    {
        std::lock_guard lock(gate_);
        if(!active_||id!=serial_)return Status::failed;
        if(now>=deadline_||width!=frame_.width||height!=frame_.height){active_=false;return Status::failed;}
        const auto delta=vec(actual.origin)+vec(frame_.rendered.origin)*-1;
        const bool matches=applied_&&native_photo_projection::valid(actual)&&free_camera::dot(delta,delta)<.0001f&&
            free_camera::dot(vec(actual.forward),vec(frame_.rendered.forward))>.9999f&&
            free_camera::dot(vec(actual.up),vec(frame_.rendered.up))>.9999f&&
            std::abs(actual.horizontal_cotangent-frame_.rendered.horizontal_cotangent)<.0001f&&
            std::abs(actual.inverse_aspect-frame_.rendered.inverse_aspect)<.0001f;
        matching_frames_=matches?matching_frames_+1:0;
        return matching_frames_>=2?Status::ready:Status::waiting;
    }
private:
    mutable std::mutex gate_;Frame frame_{};
    std::uint64_t serial_=0,camera_epoch_=0,deadline_=0;std::uint32_t body_epoch_=0;
    unsigned matching_frames_=0;bool active_=false,applied_=false;
};
}
