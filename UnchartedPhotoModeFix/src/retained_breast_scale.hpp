#pragma once

#include <Windows.h>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include "eye_gaze_math.hpp"

namespace retained_breast_scale
{
// Session preference, independent of a frozen pose and of native actor pointers.
// One atomic word publishes both sides together; zero is the disabled sentinel.
struct Setting
{
    bool enabled=false;
    std::array<float,2> factors{1,1};
};
inline bool valid_factor(float value)
{return std::isfinite(value)&&value>=0.0001f&&value<=10000.0f;}
inline std::uint64_t encode(const Setting &setting)
{
    if(!setting.enabled||!valid_factor(setting.factors[0])||!valid_factor(setting.factors[1]))return 0;
    return std::uint64_t{std::bit_cast<std::uint32_t>(setting.factors[0])}|
        (std::uint64_t{std::bit_cast<std::uint32_t>(setting.factors[1])}<<32);
}
inline Setting decode(std::uint64_t value)
{
    if(!value)return {};
    return {true,{std::bit_cast<float>(static_cast<std::uint32_t>(value)),
                  std::bit_cast<float>(static_cast<std::uint32_t>(value>>32))}};
}
using Joints=std::array<body_pose::JointParams,eye_gaze::base_named_joint_count>;
inline bool apply(Joints &joints,const Setting &setting)
{
    if(!setting.enabled)return false;
    std::array<std::array<float,3>,2> values{};
    for(unsigned side=0;side<2;++side)
    {
        if(!valid_factor(setting.factors[side]))return false;
        for(unsigned axis=0;axis<3;++axis)
        {
            const float baseline=joints[49+side].values[axis];
            const float value=baseline*setting.factors[side];
            if(!std::isfinite(baseline)||baseline<.01f||baseline>100||
               !std::isfinite(value)||value<.01f||value>100)return false;
            values[side][axis]=value;
        }
    }
    for(unsigned side=0;side<2;++side)
        for(unsigned axis=0;axis<3;++axis)joints[49+side].values[axis]=values[side][axis];
    return true;
}

class Runtime
{
public:
    using Evaluator=void *(*)(void *,void *);
    using Invoker=void *(*)(void *,void *,Evaluator);
    using OwnerCheck=bool (*)(std::uintptr_t hierarchy,std::uintptr_t root);
    void configure(OwnerCheck owner,Invoker downstream)
    {owner_=owner;downstream_=downstream;}
    Setting setting() const{return decode(setting_.load(std::memory_order_acquire));}
    bool set(Setting value)
    {
        const auto word=encode(value);
        if(value.enabled&&!word)return false;
        setting_.store(word,std::memory_order_release);return true;
    }
    std::uint64_t applied() const{return applied_.load();}
    void *invoke(void *result,void *processing,Evaluator original)
    {
        const auto next=[&]{return downstream_?downstream_(result,processing,original):original(result,processing);};
        const auto value=setting();
        if(!value.enabled||!owner_)return next();
        const auto address=reinterpret_cast<std::uintptr_t>(processing);
        std::uintptr_t hierarchy=0,context=0,root=0,segment=0,input=0;
        std::uint32_t offset=0;
        std::array<std::uint8_t,32> header{};
        alignas(16) Joints scratch{};
        if(!read(address+0x28,hierarchy)||!read(address+8,context)||!read(context+0x10,root)||
           !owner_(hierarchy,root)||!read(address+0x38,segment)||!read(hierarchy+0x2C,offset)||
           offset<64||offset>65536||segment!=hierarchy+offset||!read(segment,header)||
           header[0]||header[1]||header[0x10]!=205||header[0x11]||header[0x12]!=89||header[0x13]||
           !read(address+0x50,input)||!read(input,scratch)||!apply(scratch,value)||
           !writable(address+0x50,sizeof(void *))||!writable(input,sizeof(scratch))||
           !owner_(hierarchy,root))return next();
        // Same synchronous, full-205-record scratch contract as eye_gaze.
        // Never scale the persistent direct-input cache or accumulate a delta.
        auto **field=reinterpret_cast<body_pose::JointParams **>(address+0x50);
        auto *saved=*field;
        if(reinterpret_cast<std::uintptr_t>(saved)!=input)return next();
        *field=scratch.data();
        struct Restore
        {body_pose::JointParams **field,*saved;~Restore(){*field=saved;}} restore{field,saved};
        void *returned=next();
        std::memcpy(saved+eye_gaze::base_joint_count,scratch.data()+eye_gaze::base_joint_count,
                    (eye_gaze::base_named_joint_count-eye_gaze::base_joint_count)*sizeof(body_pose::JointParams));
        applied_.fetch_add(1,std::memory_order_relaxed);
        return returned;
    }
private:
    template<class T> static bool read(std::uintptr_t address,T &value)
    {
        SIZE_T copied=0;
        return address>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(address),
            &value,sizeof(value),&copied)&&copied==sizeof(value);
    }
    static bool writable(std::uintptr_t address,std::size_t size)
    {
        MEMORY_BASIC_INFORMATION memory{};
        if(!address||VirtualQuery(reinterpret_cast<void *>(address),&memory,sizeof(memory))!=sizeof(memory)||
           memory.State!=MEM_COMMIT||(memory.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        const auto p=memory.Protect&0xFF;
        if(p!=PAGE_READWRITE&&p!=PAGE_EXECUTE_READWRITE&&p!=PAGE_WRITECOPY&&p!=PAGE_EXECUTE_WRITECOPY)return false;
        const auto start=reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
        return address>=start&&address-start<=memory.RegionSize&&size<=memory.RegionSize-(address-start);
    }
    std::atomic<std::uint64_t> setting_{0},applied_{0};
    OwnerCheck owner_=nullptr;
    Invoker downstream_=nullptr;
};
}
