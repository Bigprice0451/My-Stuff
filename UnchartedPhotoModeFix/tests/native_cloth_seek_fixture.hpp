#pragma once
#include "../src/cloth_pose_runtime.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>

namespace native_cloth_test
{
inline unsigned checks=0;
inline void require(bool value,const char *why)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
template<class T>inline void put(std::uintptr_t address,T value){std::memcpy(reinterpret_cast<void *>(address),&value,sizeof(value));}
inline std::uintptr_t ptr(auto &a){return reinterpret_cast<std::uintptr_t>(a.data());}
inline body_pose::JointParams joint()
{body_pose::JointParams q{};q.values[0]=q.values[1]=q.values[2]=q.values[3]=q.values[7]=q.values[11]=1;return q;}
inline cloth_pose::SolvedJoint solved()
{cloth_pose::SolvedJoint q{};q.values[0]=q.values[5]=q.values[10]=q.values[12]=q.values[13]=q.values[14]=q.values[15]=1;return q;}

}

namespace native_character_refresh
{
struct RuntimeTestAccess
{
    static SRWLOCK &gate(Runtime &r){return r.gate_;}
    static void prepare_queue(Runtime &r,std::uintptr_t base){r.base_=base;r.ready_=true;}
    static CohortTicket queued_cohort(const Runtime &r){return r.cohort_ticket_;}
    static void observe(const CohortObservation &o,auto call)
    {
        Runtime::CohortMember member{};member.began=true;
        Runtime::tls_cohort_member_=&member;Runtime::tls_observation_=o;
        call();Runtime::tls_observation_.reset();Runtime::tls_cohort_member_=nullptr;
    }
};
}
namespace cloth_pose
{
struct StepperTestAccess
{
    static SRWLOCK &gate(NativeStepper &s){return s.lock_;}
    static bool deferred(const NativeStepper &s){return s.local_time_deferred_.load();}
    static void install(NativeStepper &s){s.installed_=true;}
    static void acknowledge(NativeStepper &s,std::size_t i){s.states_[i].first_reset=true;}
    static void fail_collider(NativeStepper &s,std::size_t i){s.states_[i].collision_failed=true;}
};
struct NativeSeekTestAccess
{
    static void install(Runtime &r){StepperTestAccess::install(r.stepper_);}
    static void acknowledge(Runtime &r,std::size_t i){StepperTestAccess::acknowledge(r.stepper_,i);}
    static void fail_collider(Runtime &r,std::size_t i){StepperTestAccess::fail_collider(r.stepper_,i);}
    static void timeout(Runtime &r){r.native_.started=GetTickCount64()-6000;}
    static bool capture_invalidated(const Runtime &r)
    {
        return !r.native_.owner.player && !r.native_.client && !r.native_.capture_phase &&
            std::none_of(r.native_.present.begin(),r.native_.present.end(),[](bool present){return present;});
    }
};
}
namespace native_cloth_test
{
struct Fixture
{
    std::uintptr_t base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x7047000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    std::array<std::uint8_t,0x380*6> pool{};
    std::array<std::array<std::uint8_t,0xA00>,6> actors{},indirect{},skeleton{},hierarchy{},composite{},cloth{};
    std::array<std::uint8_t,0x900> clocks{};
    std::array<body_pose::JointParams,89> cache{};
    std::array<std::array<body_pose::JointParams,109>,3> child_cache{};
    cloth_pose::Owner owner{};
    Fixture()
    {
        require(base!=0,"private supported-size fixture image");
        const std::array<std::uint8_t,7> a{0x4C,0x8B,0x05,0xF8,0xCD,0xF4,0x04};put(base+0x1783401,a);
        const std::array<std::uint8_t,14>b{0xC5,0xF8,0x10,0x44,0x24,0x30,0xC5,0xF8,0x11,0x87,0xA8,0x01,0,0};put(base+0x177F96F,b);
        put(base+0x66D0200,ptr(pool));put(base+0x66CE400,std::uint64_t{31});
        put(base+0x3EC258C,std::uint8_t{1});put(base+0x37E0250,ptr(clocks));put(base+0x3FE1088,ptr(clocks));put(ptr(clocks),base+0x28FB968);
        for(unsigned i=0;i<3;++i)put(ptr(clocks)+0xA0+i*0x70,std::int16_t{1});
        for(unsigned i=0;i<6;++i)
        {
            const auto data=ptr(pool)+i*0x380,actor=ptr(actors[i]);
            put(data+0x1A8,ptr(indirect[i]));put(data+0x1B0,i+10);put(ptr(indirect[i])+8,actor);
            put(actor+0xA8,ptr(indirect[i]));put(actor+0xBC,i+10);put(actor+0x1A8,data);
            put(data+0x18,ptr(skeleton[i]));put(data+0x20,ptr(hierarchy[i]));put(ptr(skeleton[i])+0x40,ptr(hierarchy[i]));
            std::array<float,16> root{};root[0]=root[5]=root[10]=root[15]=1;put(data+0x1C0,root);
            if(i>0)
            {
                put(actor,base+0x2BAF780);put(actor+0x38,std::uint32_t{0xE5A1DFE0});put(actor+0x4E0,ptr(indirect[i==4?5:0]));put(actor+0x4E8,std::uint32_t{i==4?15u:10u});
                put(actor+0x238,ptr(composite[i]));put(ptr(composite[i])+8,actor);put(ptr(composite[i])+0x140,std::uint32_t{1});
                put(ptr(composite[i])+0x148,ptr(cloth[i]));put(ptr(cloth[i])+0x540,actor);
                const auto &rig=cloth_pose::mapping::rigs[(i-1)%3];
                put(ptr(hierarchy[i])+4,rig.identity);put(ptr(hierarchy[i])+0x10,rig.count);put(ptr(hierarchy[i])+0x12,rig.count);
                if(i<=3)
                {
                    auto &cache=child_cache[i-1];for(auto &q:cache)q=joint();
                    for(unsigned j=0;j<rig.followers;++j)if(rig.face[j])cache[j].values[8]=5;
                    put(data+0x100,ptr(cache));
                }
            }
        }
        put(ptr(actors[0]),base+0x2A4BFE8);for(auto &q:cache)q=joint();put(ptr(pool)+0x100,ptr(cache));
        owner={ptr(actors[0]),ptr(pool),ptr(hierarchy[0]),10};
    }
    ~Fixture(){VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);}
};
struct NativeCall
{
    std::array<std::uint8_t,0x100> processing{},context{};
    std::array<std::uint16_t,16> segment{};
    std::array<body_pose::JointParams,109> inputs{};
    std::array<cloth_pose::SolvedJoint,206> outputs{};
    void prepare(Fixture &f,unsigned i,std::uint16_t start,std::uint16_t count)
    {
        put(ptr(context)+0x10,ptr(f.pool)+i*0x380+0x1C0);put(ptr(processing)+8,ptr(context));
        put(ptr(processing)+0x28,ptr(f.hierarchy[i]));segment[0]=start;segment[8]=count;
        put(ptr(processing)+0x38,ptr(segment));put(ptr(processing)+0x50,ptr(inputs));put(ptr(processing)+0x58,ptr(outputs));
        for(auto &q:inputs)q=joint();for(auto &q:outputs)q=solved();
        if(i==0)for(auto &q:outputs)q.values[3]=10;
    }
    static void *evaluate(void *out,void *p)
    {
        std::uintptr_t input=0,output=0,record=0;
        std::memcpy(&input,static_cast<std::uint8_t *>(p)+0x50,8);std::memcpy(&output,static_cast<std::uint8_t *>(p)+0x58,8);
        std::memcpy(&record,static_cast<std::uint8_t *>(p)+0x38,8);
        auto *j=reinterpret_cast<body_pose::JointParams *>(input);
        const auto count=*reinterpret_cast<std::uint16_t *>(record+16);
        for(unsigned i=0;i<count;++i)
        {
            auto q=solved();q.values[3]=j[i].values[8];q.values[7]=j[i].values[9];q.values[11]=j[i].values[10];
            put(output+(i+1)*sizeof(q),q);
        }
        j[count-1].values[8]=77;return out;
    }
};
}
