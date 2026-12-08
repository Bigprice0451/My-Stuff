#pragma once
#include <array>
#include <cmath>
#include "free_camera_math.hpp"

// Reusable whole-figure transform, independent of native actor addresses.
// Metres, degrees, Y up, column-major matrices and column vectors. Rotation
// is world X then Y then Z around the original actor foot/root, never a joint.
namespace character_transform
{
using Vec3=free_camera::Vec3;
using Quaternion=free_camera::Quaternion;
struct alignas(16) Matrix
{
    std::array<float,16> values{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    bool operator==(const Matrix &) const=default;
};
struct Controls
{
    std::array<float,3> translation{},rotation{};
    bool operator==(const Controls &) const=default;
};
inline bool valid(const Controls &c)
{
    for(float v:c.translation)if(!std::isfinite(v))return false;
    for(float v:c.rotation)if(!std::isfinite(v))return false;
    return true;
}
inline bool valid(const Matrix &m)
{
    for(float v:m.values)if(!std::isfinite(v))return false;
    const auto &v=m.values;
    const double determinant=double(v[0])*(double(v[5])*v[10]-double(v[9])*v[6])-
        double(v[4])*(double(v[1])*v[10]-double(v[9])*v[2])+
        double(v[8])*(double(v[1])*v[6]-double(v[5])*v[2]);
    return std::isfinite(determinant)&&determinant>0&&
        std::abs(m.values[3])<.0001f&&std::abs(m.values[7])<.0001f&&
        std::abs(m.values[11])<.0001f&&std::abs(m.values[15]-1)<.0001f;
}
inline Quaternion orientation(const Controls &c)
{
    constexpr double radians=3.14159265358979323846/180.0;
    auto axis=[&](unsigned i)
    {
        const double a=std::remainder(double(c.rotation[i]),360.0)*radians*.5;
        Quaternion q{0,0,0,static_cast<float>(std::cos(a))};
        const float s=static_cast<float>(std::sin(a));
        if(i==0)q.x=s;else if(i==1)q.y=s;else q.z=s;
        return q;
    };
    return free_camera::multiply(axis(2),free_camera::multiply(axis(1),axis(0)));
}
inline bool compose(const Matrix &baseline,const Controls &c,Matrix &out)
{
    if(!valid(baseline)||!valid(c))return false;
    if(c==Controls{}){out=baseline;return true;}
    Matrix result=baseline;
    const auto q=orientation(c);
    for(unsigned column=0;column<3;++column)
    {
        const auto index=column*4;
        const auto v=free_camera::rotate(q,{baseline.values[index],baseline.values[index+1],baseline.values[index+2]});
        result.values[index]=v.x;result.values[index+1]=v.y;result.values[index+2]=v.z;
    }
    for(unsigned i=0;i<3;++i)result.values[12+i]=baseline.values[12+i]+c.translation[i];
    if(!valid(result))return false;
    out=result;return true;
}
}
