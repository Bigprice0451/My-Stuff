#include "../src/native_photo_freeze.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>

static void check(bool okay,const char *message)
{if(!okay){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
template<class T> static void put(std::uintptr_t address,T value){std::memcpy(reinterpret_cast<void *>(address),&value,sizeof(value));}
// Preserved pre-optimization implementation, used only as a parity and cost
// reference against the production reader. Neither fixture touches the game.
static bool old_guard(std::uintptr_t base)
{
    using native_photo::read;
    std::uint8_t active=0;std::uintptr_t manager=0,alias=0,vtable=0;
    if(!read(base+0x3EC258C,active)||active!=1||!read(base+0x37E0250,manager)||
        !read(base+0x3FE1088,alias)||manager!=alias||!read(manager,vtable)||vtable!=base+0x28FB968)return false;
    for(unsigned i=0;i<3;++i)
    {
        float delta=1;std::int64_t ticks=1;std::int16_t pauses=0;
        const auto clock=manager+i*0x70;
        if(!read(clock+0x80,delta)||!read(clock+0x88,ticks)||!read(clock+0xA0,pauses)||delta!=0||ticks!=0||pauses<=0)return false;
    }
    return true;
}
int main()
{
    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x4000000,MEM_RESERVE,PAGE_READWRITE));
    check(base!=0,"reserve isolated module address space");
    for(const auto rva:{0x3EC258C,0x37E0250,0x3FE1088})
        check(VirtualAlloc(reinterpret_cast<void *>(base+(rva&~0xFFF)),0x1000,MEM_COMMIT,PAGE_READWRITE)!=nullptr,"commit isolated field page");
    const auto manager=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x1000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    check(manager!=0,"allocate isolated clocks");
    put(base+0x3EC258C,std::uint8_t{1});put(base+0x37E0250,manager);put(base+0x3FE1088,manager);put(manager,base+0x28FB968);
    for(unsigned i=0;i<3;++i)put(manager+i*0x70+0xA0,std::int16_t{1});
    auto parity=[&](bool expected){check(old_guard(base)==expected,"reference result");check(native_photo::strictly_frozen(base)==expected,"production result matches reference");};
    parity(true);
    for(unsigned i=0;i<3;++i)
    {
        const auto clock=manager+i*0x70;
        for(float delta:{.001f,-.001f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()})
        {put(clock+0x80,delta);parity(false);}
        put(clock+0x80,-0.0f);parity(true);put(clock+0x80,0.0f);
        for(std::int64_t ticks:{std::int64_t{1},std::int64_t{-1},std::numeric_limits<std::int64_t>::max()})
        {put(clock+0x88,ticks);parity(false);}
        put(clock+0x88,std::int64_t{0});
        for(std::int16_t pause:{std::int16_t{0},std::int16_t{-1}}){put(clock+0xA0,pause);parity(false);}
        put(clock+0xA0,std::int16_t{2});parity(true);
    }
    put(base+0x3FE1088,manager+8);parity(false);put(base+0x3FE1088,manager);
    put(manager,base+0x28FB960);parity(false);put(manager,base+0x28FB968);
    put(base+0x3EC258C,std::uint8_t{0});parity(false);put(base+0x3EC258C,std::uint8_t{1});
    DWORD protection=0;check(VirtualProtect(reinterpret_cast<void *>(manager),0x1000,PAGE_NOACCESS,&protection)!=0,"protect isolated clocks");
    parity(false);check(VirtualProtect(reinterpret_cast<void *>(manager),0x1000,protection,&protection)!=0,"restore isolated clocks");
    LARGE_INTEGER frequency{},start{},end{};QueryPerformanceFrequency(&frequency);
    auto measure=[&](bool(*guard)(std::uintptr_t))
    {
        QueryPerformanceCounter(&start);
        for(unsigned i=0;i<10000;++i)check(guard(base),"benchmark guard remains frozen");
        QueryPerformanceCounter(&end);return double(end.QuadPart-start.QuadPart)*100.0/frequency.QuadPart;
    };
    std::array<double,5> before{},after{};
    for(unsigned i=0;i<5;++i)
    {
        if(i%2){after[i]=measure(native_photo::strictly_frozen);before[i]=measure(old_guard);}
        else{before[i]=measure(old_guard);after[i]=measure(native_photo::strictly_frozen);}
    }
    std::sort(before.begin(),before.end());std::sort(after.begin(),after.end());
    std::printf("PASS: three-clock, float/tick/pause, identity and inaccessible-memory parity.\n");
    std::printf("Isolated guard median: before %.3f us/call; after %.3f us/call. 14 -> 8 guarded reads.\n",before[2],after[2]);
    std::puts("This microbenchmark is not a measured game FPS improvement.");
    VirtualFree(reinterpret_cast<void *>(manager),0,MEM_RELEASE);VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
}
