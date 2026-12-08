#pragma once

#include "body_pose_data.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>

namespace eye_gaze
{
struct Vec3 { float x = 0, y = 0, z = 0; };
struct Targets { Vec3 left{},right{}; };
struct Quat { float x = 0, y = 0, z = 0, w = 1; };
// Native Mat44 memory is four columns, including translation at floats12..14.
struct Matrix { float values[16]{}; };
constexpr std::size_t base_joint_count = 89;
// Hierarchy evaluation expands the direct inputs into this full named-node
// workspace. Native217BF30 allocates segment+10 times48, not segment+12 times48.
constexpr std::size_t base_named_joint_count = 205;
constexpr std::array<std::size_t, 9> head_chain{0,25,26,27,28,29,42,43,44};
constexpr std::array<std::size_t, 2> eye_inputs{45,46};
constexpr float pi = 3.14159265358979323846f;
constexpr float max_yaw = 35.0f * pi / 180.0f;
constexpr float max_pitch = 25.0f * pi / 180.0f;
constexpr float min_target_distance = 0.08f;

enum class Status { idle, applied, clamped, invalid_input, invalid_target, behind_head, native_thawed, context_mismatch };

inline bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline Quat multiply(Quat a, Quat b)
{
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
            a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
inline bool normalize(Quat &q)
{
    const float length = q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    if (!std::isfinite(length) || length < 0.25f || length > 4.0f) return false;
    const float inverse = 1.0f/std::sqrt(length);
    q = {q.x*inverse,q.y*inverse,q.z*inverse,q.w*inverse};
    return true;
}
inline Matrix identity()
{
    Matrix m{};
    m.values[0] = m.values[5] = m.values[10] = m.values[15] = 1.0f;
    return m;
}
inline Matrix multiply(const Matrix &a, const Matrix &b)
{
    Matrix result{};
    for (std::size_t column = 0; column < 4; ++column)
        for (std::size_t row = 0; row < 4; ++row)
            for (std::size_t k = 0; k < 4; ++k)
                result.values[column*4+row] += a.values[k*4+row]*b.values[column*4+k];
    return result;
}
inline Vec3 transform_point(const Matrix &m, Vec3 v)
{
    return {m.values[0]*v.x+m.values[4]*v.y+m.values[8]*v.z+m.values[12],
            m.values[1]*v.x+m.values[5]*v.y+m.values[9]*v.z+m.values[13],
            m.values[2]*v.x+m.values[6]*v.y+m.values[10]*v.z+m.values[14]};
}
inline bool local_matrix(const body_pose::JointParams &joint, Matrix &m)
{
    const auto *p = joint.values;
    for (float v : joint.values) if (!std::isfinite(v) || std::abs(v) > 100000.0f) return false;
    for (std::size_t i = 0; i < 3; ++i) if (p[i] < 0.01f || p[i] > 100.0f) return false;
    Quat q{p[4],p[5],p[6],p[7]};
    if (!normalize(q)) return false;
    m = identity();
    const float xx=q.x*q.x, yy=q.y*q.y, zz=q.z*q.z, xy=q.x*q.y, xz=q.x*q.z, yz=q.y*q.z;
    const float wx=q.w*q.x, wy=q.w*q.y, wz=q.w*q.z;
    m.values[0]=(1-2*(yy+zz))*p[0]; m.values[1]=2*(xy+wz)*p[0]; m.values[2]=2*(xz-wy)*p[0];
    m.values[4]=2*(xy-wz)*p[1]; m.values[5]=(1-2*(xx+zz))*p[1]; m.values[6]=2*(yz+wx)*p[1];
    m.values[8]=2*(xz+wy)*p[2]; m.values[9]=2*(yz-wx)*p[2]; m.values[10]=(1-2*(xx+yy))*p[2];
    m.values[12]=p[8]; m.values[13]=p[9]; m.values[14]=p[10];
    return true;
}
inline bool inverse_point(const Matrix &m, Vec3 world, Vec3 &local)
{
    for (float value : m.values) if (!std::isfinite(value)) return false;
    if (!finite(world) || std::abs(m.values[3]) > 0.001f || std::abs(m.values[7]) > 0.001f ||
        std::abs(m.values[11]) > 0.001f || std::abs(m.values[15]-1) > 0.001f) return false;
    // A full affine inverse preserves correctness with native positive scale.
    // Double intermediates avoid cancellation at the game's kilometre offsets.
    const double a=m.values[0], b=m.values[4], c=m.values[8], d=m.values[1], e=m.values[5], f=m.values[9];
    const double g=m.values[2], h=m.values[6], i=m.values[10];
    const double determinant=a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g);
    if (!std::isfinite(determinant) || determinant < 0.000001 || determinant > 1000000.0) return false;
    const double x=static_cast<double>(world.x)-m.values[12], y=static_cast<double>(world.y)-m.values[13];
    const double z=static_cast<double>(world.z)-m.values[14];
    local = {static_cast<float>(((e*i-f*h)*x+(c*h-b*i)*y+(b*f-c*e)*z)/determinant),
             static_cast<float>(((f*g-d*i)*x+(a*i-c*g)*y+(c*d-a*f)*z)/determinant),
             static_cast<float>(((d*h-e*g)*x+(b*g-a*h)*y+(a*e-b*d)*z)/determinant)};
    return finite(local);
}
inline bool head_matrix(std::span<const body_pose::JointParams> joints,
                        const Matrix &object_root, Matrix &head)
{
    if (joints.size() < base_joint_count) return false;
    head = object_root;
    for (auto input : head_chain)
    {
        Matrix local{};
        if (!local_matrix(joints[input], local)) return false;
        head = multiply(head, local);
    }
    return true;
}

// Only the quaternion components of inputs45/46 can change. Eyelids, facial
// controls, eye translations/scales, and every imported-body input stay exact.
// The caller supplies a PRIVATE copy after native expression/body evaluation.
inline Status look_at_targets(std::span<body_pose::JointParams> joints,
                              const Matrix &object_root, const Targets &cameras)
{
    Matrix head{};
    if (!head_matrix(joints, object_root, head)) return Status::invalid_input;
    std::array<Quat, 2> rotations{};
    bool clamped = false;
    for (std::size_t eye = 0; eye < eye_inputs.size(); ++eye)
    {
        // Native order is r_eyeball45, l_eyeball46. UI labels use anatomical
        // sides, independent of the camera's view of the character.
        Vec3 target{};
        if(!inverse_point(head,eye==0?cameras.right:cameras.left,target))return Status::invalid_input;
        const auto &p = joints[eye_inputs[eye]].values;
        for (std::size_t component = 8; component < 11; ++component)
            if (!std::isfinite(p[component])) return Status::invalid_input;
        // Both native bind eye orientations are +90deg aroundX. Converting
        // head-space into that neutral eye space maps (x,y,z) to (x,z,-y).
        const Vec3 direction{target.x-p[8], target.z-p[10], -(target.y-p[9])};
        const float squared = direction.x*direction.x+direction.y*direction.y+direction.z*direction.z;
        if (!std::isfinite(squared) || squared < min_target_distance*min_target_distance) return Status::invalid_target;
        if (direction.z <= 0.0f) return Status::behind_head;
        const float yaw = std::atan2(direction.x,direction.z);
        const float pitch = std::atan2(direction.y,std::hypot(direction.x,direction.z));
        const float y = std::clamp(yaw,-max_yaw,max_yaw), pch = std::clamp(pitch,-max_pitch,max_pitch);
        clamped = clamped || y != yaw || pch != pitch;
        constexpr float half_root = 0.7071067811865475f;
        const Quat yaw_q{0,std::sin(y*0.5f),0,std::cos(y*0.5f)};
        const Quat pitch_q{-std::sin(pch*0.5f),0,0,std::cos(pch*0.5f)};
        rotations[eye] = multiply(Quat{half_root,0,0,half_root},multiply(yaw_q,pitch_q));
        if (!normalize(rotations[eye])) return Status::invalid_input;
    }
    for (std::size_t eye = 0; eye < eye_inputs.size(); ++eye)
        std::memcpy(joints[eye_inputs[eye]].values+4,&rotations[eye],sizeof(Quat));
    return clamped ? Status::clamped : Status::applied;
}
inline Status look_at(std::span<body_pose::JointParams> joints,const Matrix &root,Vec3 camera)
{return look_at_targets(joints,root,{camera,camera});}
}
