#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include "cloth_pose_followers.hpp"

namespace cloth_pose
{
struct Owner
{
    std::uintptr_t player=0,data=0,hierarchy=0;
    std::uint32_t generation=0;
    bool operator==(const Owner &) const = default;
};
struct NativeChild
{
    std::uintptr_t process=0,data=0,cloth=0,hierarchy=0;
    std::uint32_t generation=0;
    bool operator==(const NativeChild &) const = default;
};
struct NativeInventory
{
    std::uintptr_t pool=0;
    std::array<NativeChild,mapping::rigs.size()> children{};
    std::uint32_t mask=0;
    bool operator==(const NativeInventory &) const = default;
};

// Native 177F7F0 allocates one of 1536 FgData records (stride 380), writes
// its owner handle at +1A8, and marks 66CE200. Frame-start 1780CA0 moves that bit
// to 66CE400; 177FA70 clears both and marks the deferred-free 66CE600 set.
// 1783380 traverses this same bounded pool. Attachment slot +1E0 is NOT an
// inventory: multiple cloth processes share one slot, and their process-tree
// parent need not be Chloe. Inspection only; no native allocator lock is taken.
template<class Reader>
bool read_native_inventory(std::uintptr_t base,const Owner &owner,Reader &&read,NativeInventory &out)
{
    std::array<std::uint8_t,7> pool_guard{};
    std::array<std::uint8_t,14> allocation_guard{};
    if(!read(base+0x1783401,pool_guard)||pool_guard!=std::array<std::uint8_t,7>{0x4C,0x8B,0x05,0xF8,0xCD,0xF4,0x04}||
       !read(base+0x177F96F,allocation_guard)||allocation_guard!=std::array<std::uint8_t,14>{
           0xC5,0xF8,0x10,0x44,0x24,0x30,0xC5,0xF8,0x11,0x87,0xA8,0x01,0x00,0x00})return false;
    auto resolve=[&](std::uintptr_t address,std::uintptr_t &object,std::uint32_t &generation)
    {
        std::uintptr_t indirect=0,reciprocal=0;std::uint32_t current=0;
        return read(address,indirect)&&indirect&&read(address+8,generation)&&generation&&
            read(indirect+8,object)&&object&&read(object+0xBC,current)&&current==generation&&
            read(object+0xA8,reciprocal)&&reciprocal==indirect;
    };
    auto owner_valid=[&]()
    {
        std::uintptr_t object=0,data=0,hierarchy=0;std::uint32_t generation=0;
        return owner.player&&owner.data&&owner.hierarchy&&owner.generation&&
            resolve(owner.data+0x1A8,object,generation)&&object==owner.player&&generation==owner.generation&&
            read(object+0x1A8,data)&&data==owner.data&&read(data+0x20,hierarchy)&&hierarchy==owner.hierarchy;
    };
    auto once=[&](NativeInventory &result)
    {
        std::array<std::uint64_t,192> masks{},after{};
        std::uintptr_t pool_after=0;
        if(!owner_valid()||!read(base+0x66D0200,result.pool)||!result.pool||
           !read(base+0x66CE200,masks))return false;
        for(std::size_t index=0;index<1536;++index)
        {
            const auto bit=std::uint64_t{1}<<(index%64);
            if(!((masks[index/64]|masks[64+index/64])&bit))continue;
            const auto data=result.pool+index*0x380;
            std::uintptr_t process=0,vtable=0;std::uint32_t generation=0,type=0;
            if(!resolve(data+0x1A8,process,generation)||!read(process,vtable)||!read(process+0x38,type))return false;
            // Same exact native class hash checked by the game at1F3A2A9.
            // A changed vtable for that class must not silently disappear.
            if(vtable!=base+0x2BAF780&&type!=0xE5A1DFE0)continue;
            std::uintptr_t parent=0;std::uint32_t parent_generation=0;
            if(!resolve(process+0x4E0,parent,parent_generation))return false;
            if(parent!=owner.player||parent_generation!=owner.generation)continue;
            if(vtable!=base+0x2BAF780||type!=0xE5A1DFE0)return false;
            std::uintptr_t own_data=0,hierarchy=0,skeleton=0,art_hierarchy=0,composite=0,composite_owner=0,cloth=0,cloth_owner=0;
            std::uint32_t id=0,cloth_count=0;std::uint16_t named=0,direct=0;
            if((masks[128+index/64]&bit)||!read(process+0x1A8,own_data)||own_data!=data||
               !read(data+0x18,skeleton)||!skeleton||!read(data+0x20,hierarchy)||!hierarchy||
               !read(skeleton+0x40,art_hierarchy)||art_hierarchy!=hierarchy||
               !read(hierarchy+4,id)||!read(hierarchy+0x10,named)||!read(hierarchy+0x12,direct)||
               !read(process+0x238,composite)||!composite||!read(composite+8,composite_owner)||composite_owner!=process||
               !read(composite+0x140,cloth_count)||cloth_count!=1||!read(composite+0x148,cloth)||!cloth||
               !read(cloth+0x540,cloth_owner)||cloth_owner!=process)return false;
            std::size_t rig=0;
            while(rig<mapping::rigs.size()&&mapping::rigs[rig].identity!=id)++rig;
            // An actual unsupported/duplicate Chloe cloth rig rejects the
            // entire transaction; absence is never replaced by a guessed bit.
            if(rig==mapping::rigs.size()||named!=mapping::rigs[rig].count||direct!=named||
               (result.mask&(1u<<rig)))return false;
            result.children[rig]={process,data,cloth,hierarchy,generation};result.mask|=1u<<rig;
        }
        return read(base+0x66D0200,pool_after)&&pool_after==result.pool&&
            read(base+0x66CE200,after)&&after==masks&&owner_valid();
    };
    NativeInventory first{},second{};
    if(!once(first)||!once(second)||first!=second)return false;
    out=first;return true;
}
}
