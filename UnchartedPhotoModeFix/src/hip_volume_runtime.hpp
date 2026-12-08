#pragma once
#include <Windows.h>
#include <atomic>
#include <cstring>
#include "hip_volume_math.hpp"

namespace hip_volume
{
struct Setting {bool enabled=true,gameplay=false;};
class Runtime
{
public:
    using Evaluator=void *(*)(void *,void *);
    using Invoker=void *(*)(void *,void *,Evaluator);
    using OwnerCheck=bool (*)(bool gameplay,std::uintptr_t hierarchy,std::uintptr_t root);
    void configure(OwnerCheck owner,Invoker downstream){owner_=owner;downstream_=downstream;}
    Setting setting()const{const auto bits=setting_.load(std::memory_order_acquire);return {bool(bits&1),bool(bits&2)};}
    void set(Setting value){setting_.store((value.enabled?1:0)|(value.gameplay?2:0),std::memory_order_release);}
    std::uint64_t applied()const{return applied_.load();}
    std::uint64_t rejected()const{return rejected_.load();}
    std::uint64_t limited()const{return limited_.load();}
    void *invoke(void *result,void *processing,Evaluator original)
    {
        const auto next=[&]{return downstream_?downstream_(result,processing,original):original(result,processing);};
        const auto bits=setting_.load(std::memory_order_acquire);
        if(!(bits&1)||!owner_)return next();
        const auto address=reinterpret_cast<std::uintptr_t>(processing);
        std::uintptr_t hierarchy=0,context=0,root=0,segment=0;std::uint32_t offset=0;
        std::array<std::uint8_t,32> header{};
        if(!read(address+0x28,hierarchy)||!read(address+8,context)||!read(context+0x10,root)||
           !owner_(bits&2,hierarchy,root)||!read(address+0x38,segment)||!read(hierarchy+0x2C,offset)||
           offset<64||offset>65536||segment!=hierarchy+offset||!read(segment,header)||
           header[0]||header[1]||header[0x10]!=205||header[0x11]||header[0x12]!=89||header[0x13]||!header[15])return next();
        // No additional hook or engine invocation: operate on this callback's
        // fresh solved records after native evaluation and before OutputWorld.
        void *returned=next();
        if(!TryAcquireSRWLockExclusive(&gate_))return returned;
        struct Release {SRWLOCK *gate;~Release(){ReleaseSRWLockExclusive(gate);}} release{&gate_};
        std::uintptr_t worlds=0;std::uint32_t status=1;
        if(returned!=result||!read(reinterpret_cast<std::uintptr_t>(result),status)||status||
           !original_bind_matches(hierarchy)||!read(address+0x58,worlds)||!read(worlds,snapshot_))return returned;
        Inputs inputs{};for(unsigned i=0;i<inputs.size();++i)inputs[i]=snapshot_[rig::bones[i].named+1];
        Correction correction{};
        if(!calculate(inputs,workspace_,correction)){rejected_.fetch_add(1,std::memory_order_relaxed);return returned;}
        if(correction.guard<.999)limited_.fetch_add(1,std::memory_order_relaxed);
        if(length(correction.translation[0])+length(correction.translation[1])<1e-10)return returned;
        std::array<Record,2> adjusted{};
        for(unsigned side=0;side<2;++side)
        {
            adjusted[side]=snapshot_[rig::helpers[side]+1];
            for(unsigned axis=0;axis<3;++axis)adjusted[side][4*axis+3]+=static_cast<float>(correction.translation[side][axis]);
            if(!writable(worlds+(rig::helpers[side]+1)*sizeof(Record),sizeof(Record)))return returned;
        }
        std::uintptr_t current_worlds=0;
        if(setting_.load(std::memory_order_acquire)!=bits||!owner_(bits&2,hierarchy,root)||
           !read(address+0x58,current_worlds)||current_worlds!=worlds)return returned;
        for(unsigned side=0;side<2;++side)
        {
            auto *target=reinterpret_cast<Record *>(worlds)+(rig::helpers[side]+1);
            // Never change direct pose inputs, helper rotations/scales or the
            // source mesh. Native evaluation replaces these six values afresh.
            for(unsigned axis=0;axis<3;++axis)(*target)[4*axis+3]=adjusted[side][4*axis+3];
        }
        applied_.fetch_add(1,std::memory_order_relaxed);return returned;
    }
private:
    template<class T>static bool read(std::uintptr_t address,T &value)
    {
        SIZE_T copied=0;
        return address>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(address),
            &value,sizeof(value),&copied)&&copied==sizeof(value);
    }
    static bool original_bind_matches(std::uintptr_t hierarchy)
    {
        std::uint32_t offset=0;
        if(!read(hierarchy+0x28,offset)||offset<64||offset>1048576)return false;
        for(const auto &bone:rig::bones)
        {
            std::array<float,12> inverse{};
            if(!read(hierarchy+offset+bone.named*sizeof(inverse),inverse))return false;
            for(unsigned i=0;i<inverse.size();++i)
                if(inverse[i]!=static_cast<float>(bone.inverse_bind[i]))return false;
        }
        return true;
    }
    static bool writable(std::uintptr_t address,std::size_t size)
    {
        MEMORY_BASIC_INFORMATION memory{};
        if(!address||VirtualQuery(reinterpret_cast<void *>(address),&memory,sizeof(memory))!=sizeof(memory)||
           memory.State!=MEM_COMMIT||(memory.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        const auto protection=memory.Protect&0xFF;
        if(protection!=PAGE_READWRITE&&protection!=PAGE_EXECUTE_READWRITE&&protection!=PAGE_WRITECOPY&&protection!=PAGE_EXECUTE_WRITECOPY)return false;
        const auto start=reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
        return address>=start&&address-start<=memory.RegionSize&&size<=memory.RegionSize-(address-start);
    }
    SRWLOCK gate_=SRWLOCK_INIT;
    Workspace workspace_{};
    std::array<Record,206> snapshot_{};
    std::atomic<std::uint8_t> setting_{1};
    std::atomic<std::uint64_t> applied_{0},rejected_{0},limited_{0};
    OwnerCheck owner_=nullptr;Invoker downstream_=nullptr;
};
}
