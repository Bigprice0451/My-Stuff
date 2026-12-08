#pragma once

#include "native_photo_freeze.hpp"
#include <algorithm>
#include <array>
#include <cmath>

// Final render-camera basis and perspective coefficients, including native
// roll and installed aspect corrections. Never rotate by Photo roll again.
// Evidence and the original native ray fixture: NATIVE-PHOTO-PROJECTION.md.
namespace native_photo_projection
{
using Vec3=std::array<float,3>;
struct Snapshot
{
    std::uintptr_t indirect=0,manager=0,camera=0;
    std::uint32_t generation=0;
    Vec3 origin{},right{},up{},forward{};
    float inverse_aspect=0,horizontal_cotangent=0;
    bool operator==(const Snapshot &) const = default;
};
inline float dot(const Vec3 &a,const Vec3 &b)
{ return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
inline bool finite(const Vec3 &a)
{ return std::isfinite(a[0])&&std::isfinite(a[1])&&std::isfinite(a[2]); }
inline bool valid(const Snapshot &s)
{
    return finite(s.origin)&&finite(s.right)&&finite(s.up)&&finite(s.forward)&&
        std::isfinite(s.inverse_aspect)&&s.inverse_aspect>0.1f&&s.inverse_aspect<4.0f&&
        std::isfinite(s.horizontal_cotangent)&&s.horizontal_cotangent>0.0001f&&s.horizontal_cotangent<10000.0f&&
        std::fabs(dot(s.right,s.right)-1)<0.002f&&std::fabs(dot(s.up,s.up)-1)<0.002f&&
        std::fabs(dot(s.forward,s.forward)-1)<0.002f&&std::fabs(dot(s.right,s.up))<0.002f&&
        std::fabs(dot(s.right,s.forward))<0.002f&&std::fabs(dot(s.up,s.forward))<0.002f;
}
// Pixel origin is viewport top-left. Offscreen points are returned normally;
// behind-camera/invalid points fail without changing the caller's output.
inline bool project(const Snapshot &s,const Vec3 &world,float width,float height,std::array<float,2> &pixel)
{
    if (!valid(s)||!finite(world)||!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0) return false;
    const Vec3 delta{world[0]-s.origin[0],world[1]-s.origin[1],world[2]-s.origin[2]};
    const float depth=dot(delta,s.forward);
    if (!std::isfinite(depth)||depth<=0.0001f) return false;
    const float x=dot(delta,s.right)*s.horizontal_cotangent/depth;
    const float y=dot(delta,s.up)*s.horizontal_cotangent/(depth*s.inverse_aspect);
    const std::array<float,2> result{(x+1)*width*0.5f,(1-y)*height*0.5f};
    if (!std::isfinite(result[0])||!std::isfinite(result[1])) return false;
    pixel=result;return true;
}
inline bool ray(const Snapshot &s,const std::array<float,2> &pixel,float width,float height,Vec3 &origin,Vec3 &direction)
{
    if (!valid(s)||!std::isfinite(pixel[0])||!std::isfinite(pixel[1])||!std::isfinite(width)||
        !std::isfinite(height)||width<=0||height<=0) return false;
    const float x=(2*pixel[0]/width-1)/s.horizontal_cotangent;
    const float y=(1-2*pixel[1]/height)*s.inverse_aspect/s.horizontal_cotangent;
    Vec3 result{};
    for (unsigned i=0;i<3;++i) result[i]=s.forward[i]+s.right[i]*x+s.up[i]*y;
    const float length=std::sqrt(dot(result,result));
    if (!finite(result)||!std::isfinite(length)||length<=0.0001f) return false;
    for (auto &value:result)value/=length;
    origin=s.origin;direction=result;return true;
}

class Runtime
{
public:
    bool initialize(std::uintptr_t base,std::size_t image_size,bool host_hash_verified)
    {
        base_=0;
        if (!host_hash_verified||base<0x10000||image_size!=0x7047000) return false;
        struct Guard { std::uintptr_t rva;std::array<std::uint8_t,24> bytes;std::size_t size; };
        constexpr Guard guards[]={
            {0x1C06476,{0x48,0x8D,0x0D,0xD3,0x48,0xD7,0x04},7},
            {0x1C0CCB7,{0x48,0x8B,0x8F,0x10,0x01,0x00,0x00,0xC5,0xF8,0x77,0xE8,0x8A,0xB0,0xB1,0xFF},15},
            {0x1728150,{0x48,0x83,0xEC,0x18,0xC5,0xFA,0x10,0x05,0x98,0x10,0x4C,0x01,
                0xC5,0xFA,0x5E,0xA1,0xD4,0x03,0x00,0x00},20},
            {0x1728016,{0xC5,0xFA,0x11,0x8B,0xD4,0x03,0x00,0x00},8}};
        for (const auto &guard:guards)
        {
            std::array<std::uint8_t,24> bytes{};SIZE_T copied=0;
            if (!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(base+guard.rva),bytes.data(),
                guard.size,&copied)||copied!=guard.size||!std::equal(bytes.begin(),bytes.begin()+guard.size,guard.bytes.begin())) return false;
        }
        base_=base;return true;
    }
    // A renderer/UI callback can skip a frame when concurrent publication is
    // observed. No locks, engine calls, hooks, or writes occur here.
    bool read(Snapshot &out) const
    {
        if (!base_)return false;
        Snapshot first{},second{};
        if (!sample(first)||!sample(second)||first!=second)return false;
        out=second;return true;
    }
private:
    std::uintptr_t base_=0;
    bool sample(Snapshot &out) const
    {
        std::uint8_t active=0;std::uint32_t generation=0;
        // The verified getter's RIP-relative table is RVA697AD50.
        if (!native_photo::read(base_+0x3EC258C,active)||active!=1||
            !native_photo::read(base_+0x697AD50,out.indirect)||!out.indirect||
            !native_photo::read(base_+0x697AD58,out.generation)||!out.generation||
            !native_photo::read(out.indirect+8,out.manager)||!out.manager||
            !native_photo::read(out.manager+0xBC,generation)||generation!=out.generation||
            !native_photo::read(out.manager+0x110,out.camera)||!out.camera)return false;
        std::array<float,4> x{},y{},z{},position{};
        if (!native_photo::read(out.camera+0x40,x)||!native_photo::read(out.camera+0x50,y)||
            !native_photo::read(out.camera+0x60,z)||!native_photo::read(out.camera+0x70,position)||
            !native_photo::read(out.camera+0x3D0,out.inverse_aspect)||
            !native_photo::read(out.camera+0x3D4,out.horizontal_cotangent))return false;
        for(unsigned i=0;i<3;++i)
        {out.right[i]=-x[i];out.up[i]=y[i];out.forward[i]=z[i];out.origin[i]=position[i];}
        return valid(out);
    }
};
}
