#pragma once
#include "../src/native_cinematic_plan.hpp"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>

namespace cinematic_scene_fixture
{
constexpr std::uintptr_t base=0x140000000, manager=0x100000, node=0x110000;
constexpr std::uintptr_t process=0x120000, state=0x130000, current=0x140000;
constexpr std::uintptr_t descriptor=0x150000, actors=0x160000;
constexpr std::size_t image_size=0x7000000;
constexpr std::uintptr_t actor_node(std::size_t i){return 0x200000+i*0x10000;}
constexpr std::uintptr_t actor(std::size_t i){return actor_node(i)+0x1000;}
constexpr std::uintptr_t control(std::size_t i){return actor_node(i)+0x4000;}
constexpr std::uintptr_t data(std::size_t i){return actor_node(i)+0x5000;}
constexpr std::uintptr_t ss(std::size_t i){return actor_node(i)+0x6000;}
constexpr std::uintptr_t chain_at(std::size_t i){return actor_node(i)+0x7000;}
unsigned checks=0;
void require(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
struct Memory
{
    std::map<std::uintptr_t,std::uint8_t> bytes;
    std::function<void(Memory &,std::uintptr_t)> before_read{};
    template<class T>void put(std::uintptr_t at,const T &value)
    {
        const auto *source=reinterpret_cast<const std::uint8_t *>(&value);
        for(std::size_t i=0;i<sizeof(T);++i)bytes[at+i]=source[i];
    }
    void pointer(std::uintptr_t at,std::uintptr_t value){put(at,value);}
    void word(std::uintptr_t at,std::uint32_t value){put(at,value);}
    void byte(std::uintptr_t at,std::uint8_t value){put(at,value);}
    void handle_at(std::uintptr_t at,std::uintptr_t indirect,std::uint32_t generation)
    {pointer(at,indirect);word(at+8,generation);}
    bool operator()(std::uintptr_t at,void *destination,std::size_t length)
    {
        if(before_read)before_read(*this,at);
        auto *out=static_cast<std::uint8_t *>(destination);
        for(std::size_t i=0;i<length;++i)
        {
            const auto found=bytes.find(at+i);if(found==bytes.end())return false;
            out[i]=found->second;
        }
        return true;
    }
    Memory()
    {
        put(base+0x1D00324,std::array<std::uint8_t,7>{0x48,0x8B,0x05,0x4D,0x61,0xF6,0x04});
        put(base+0x1D03AE8,std::array<std::uint8_t,8>{0xC5,0xF8,0x10,0x81,0x88,0,0,0});
        put(base+0x1E8D731,std::array<std::uint8_t,7>{0x4D,0x8B,0x9F,0xC0,0,0,0});
        put(base+0x1C81960,std::array<std::uint8_t,4>{0x83,0x79,0x08,0x04});
        put(base+0x1E8DF36,std::array<std::uint8_t,8>{0xC5,0xF8,0x10,0x81,0xD0,1,0,0});
        put(base+0x1E8E480,std::array<std::uint8_t,8>{0xC5,0xFA,0x10,0x83,0x64,2,0,0});
        put(base+0x1E48873,std::array<std::uint8_t,8>{0xC5,0xF8,0x11,0x97,0x28,2,0,0});
        pointer(base+0x371A340,base+0x2B63370);word(base+0x371A348,0);
        pointer(base+0x6C66478,manager);handle_at(manager+0x88,node,71);
        pointer(node+8,process);word(process+0xBC,71);pointer(process,base+0x2B957A8);
        pointer(process+0xC0,state);pointer(state,current);pointer(state+8,0);
        pointer(current+0x10,descriptor);word(descriptor+0x18,0x24AC1F3B);
        byte(process+0x308,0);byte(process+0x338,0);word(process+0x264,0xFF7FFFFF);
        word(process+0x1F8,0);handle_at(process+0x200,0,0);word(process+0x2BC,0);
        byte(process+0x300,0);byte(process+0x301,0);
        word(process+0x160,0x12345678);word(process+0x17C,2);pointer(process+0x1C0,actors);
        handle_at(process+0x1D0,actor_node(0),100);handle_at(process+0x1E0,0,0);
        put(process+0x268,1.0f);byte(process+0x287,0);word(base+0x2BE8AE8,0x2B5A740E);
        for(std::size_t i=0;i<2;++i)
        {
            const auto gen=static_cast<std::uint32_t>(100+i);
            handle_at(actors+i*16,actor_node(i),gen);pointer(actor_node(i)+8,actor(i));
            word(actor(i)+0xBC,gen);pointer(actor(i),base+0x2A4BFE8);
            pointer(base+0x2A4BFE8+0x358,base+0x10FD110);
            put(base+0x10FD110,std::array<std::uint8_t,8>{0x48,0x8B,0x81,0x70,0x1E,0,0,0xC3});
            pointer(actor(i)+0x1E70,ss(i));pointer(actor(i)+0x1A0,control(i));
            pointer(control(i)+0x20,data(i));pointer(data(i)+0x10,control(i));
            handle_at(data(i)+0x1A8,actor_node(i),gen);
            handle_at(ss(i)+0x10,actor_node(i),gen);handle_at(ss(i)+0x208,node,71);
            pointer(ss(i)+0x218,chain_at(i));word(chain_at(i)+0x180,2);
            word(chain_at(i)+0x184,0x12345678);word(chain_at(i)+0x228,0);
            put(chain_at(i)+0x230,0.5f);put(chain_at(i)+0x238,2.5f);
            put(chain_at(i)+0x1A0,std::int64_t{0});put(chain_at(i)+0x1A8,std::int64_t{6442450944000});
            put(chain_at(i)+0x1B0,std::int64_t{12884901888000});
        }
    }
};
inline void add_registry(Memory &m)
{
        constexpr std::uintptr_t root=0x170000,root_handle=0x180000,type=0x190000;
        m.put(base+0x1E8E9F5,std::array<std::uint8_t,7>{0x48,0x8B,0x15,0xE4,0x86,0x5D,0x04});
        m.put(base+0x1E8CEC5,std::array<std::uint8_t,7>{0x44,0x8B,0x0D,0xA8,0x41,0xC1,0x04});
        m.pointer(base+0x64670E0,root);m.word(base+0x6AA1074,5);
        m.pointer(root,base+0x2AC16E0);m.pointer(root+0xA8,root_handle);m.pointer(root_handle+8,root);
        m.word(root+0xBC,0);m.pointer(root+0x88,node);m.pointer(root+0x90,0);
        m.pointer(root+0x30,type);m.put(type+0x20,std::uint64_t{0});m.byte(root+0x3C,1);m.byte(root+0x40,0);
        m.pointer(process+0xA8,node);m.pointer(process+0x88,0);m.pointer(process+0x90,0);
        m.pointer(process+0x30,type+0x100);m.put(type+0x120,std::uint64_t{32});
        m.byte(process+0x3C,1);m.byte(process+0x40,0);
}
}
