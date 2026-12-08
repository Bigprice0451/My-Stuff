#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace pelvis_snapshot
{
// One authoritative reader for the existing native targPelvis/world-cache
// contract. Native focus uses its owned-memory reader; cutscene follows use
// checked reads. Neither path calls an engine solver or retains actor pointers.
template<class Reader> bool read(Reader &reader,std::uintptr_t player,std::uintptr_t image,
                                std::array<float,4> &out,std::array<float,4> *rotation=nullptr)
{
    const auto field=[&]<class T>(std::uintptr_t object,std::size_t offset,T &value){
        return object>=0x10000&&object<0x7FFFFFFFFFFF&&reader(object+offset,&value,sizeof(value));};
    std::uintptr_t type=0,locators=0,animation=0,data=0,locator_data=0,table=0,hierarchy=0,cache_hierarchy=0,world=0,dirty=0;
    std::uint32_t actor_type=0,count=0,total=0,rig=0;std::uint16_t joints=0;
    if(!field(player,0,type)||type!=image+0x2A4BFE8||!field(player,0x170,actor_type)||actor_type!=0x3F334972||
       !field(player,0x1E0,locators)||!field(player,0x1A0,animation)||!field(animation,0x20,data)||
       !field(locators,0x10,locator_data)||locator_data!=data||!field(locators,4,count)||!field(locators,0,total)||
       !count||count>128||total<count||total>255||!field(locators,8,table)||!table||
       !field(data,0x20,hierarchy)||!field(data,0x30+0xC8,cache_hierarchy)||cache_hierarchy!=hierarchy||
       !field(hierarchy,4,rig)||rig!=0x4B0F5DE3||!field(hierarchy,0x10,joints)||joints!=651)return false;
    // Same bounded locator inventory used by the original ledge helper.
    for(std::uint32_t i=0;i<count;++i)
    {
        const auto record=table+i*48;std::uint32_t name=0;std::int16_t joint=-1;std::array<float,3> offset{};
        if(!field(record,0x20,name))return false;
        if(name!=0x1EC37151)continue;
        if(!field(record,0x24,joint)||joint<0||joint>=651||!field(record,0,offset)||offset!=std::array<float,3>{})return false;
        std::uint64_t bits=0;
        if(!field(data,0x30+0x40+8*(joint/64),bits)||!field(data,0x30+0xE0,dirty)||
           (dirty&&!(bits&(std::uint64_t{1}<<(joint%64))))||!field(data,0x30+0xD8,world)||!world)return false;
        if(rotation)
        {
            // Native 1687BE0 copies position followed by XYZW orientation from
            // this same published 32-byte record, then normalizes orientation.
            // Read the pair together; no root-heading fallback during turns.
            std::array<float,8> transform{};
            if(!field(world,32*joint,transform))return false;
            std::memcpy(out.data(),transform.data(),sizeof(out));
            std::memcpy(rotation->data(),transform.data()+4,sizeof(*rotation));
        }
        else if(!field(world,32*joint,out))return false;
        return true;
    }
    return false;
}
}
