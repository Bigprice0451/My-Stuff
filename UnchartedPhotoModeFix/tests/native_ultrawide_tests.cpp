#include "../src/native_ultrawide.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <algorithm>

static unsigned checks=0,frame_calls=0,frustum_calls=0;
static std::uintptr_t image=0;
static void require(bool ok,const char *why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
template<class T>static void put(std::uintptr_t p,const T &v){std::memcpy(reinterpret_cast<void *>(p),&v,sizeof(v));}
template<class T>static T get(std::uintptr_t p){T v{};std::memcpy(&v,reinterpret_cast<void *>(p),sizeof(v));return v;}
static void bytes(std::uintptr_t p,std::initializer_list<unsigned char> v){std::memcpy(reinterpret_cast<void *>(p),v.begin(),v.size());}
static void jump(std::uintptr_t p,const void *target)
{bytes(p,{0x48,0xB8});put(p+2,reinterpret_cast<std::uintptr_t>(target));bytes(p+10,{0xFF,0xE0});}
static void caller(std::uintptr_t call,std::uintptr_t target)
{
    bytes(call-4,{0x48,0x83,0xEC,0x28,0xE8});put(call+1,std::int32_t(target-call-5));
    bytes(call+5,{0x48,0x83,0xC4,0x28,0xC3});
}
using Aspect=float (*)(void *,std::uint64_t,unsigned);
using Frame=void (*)(void *,void *);
using Frustum=bool (*)(void *,const void *,float,float);
static float native_aspect(void *,std::uint64_t,unsigned mode){return mode==4?32.0f/9:16.0f/9;}
static void native_frame(void *previous,void *next)
{
    require(previous!=next,"previous and next frame identity retained");++frame_calls;
    const auto dims=get<std::uint64_t>(image+0x66E7048);
    const float ar=reinterpret_cast<Aspect>(image+0x17AD659)(nullptr,dims,2);
    const auto size=get<ultrawide::Dimensions>(image+0x66E7048);
    const ultrawide::Dimensions fitted{std::uint32_t(std::round(size.height*ar)),size.height};
    put(image+0x66E7050,fitted);
    const auto p=reinterpret_cast<std::uintptr_t>(next);
    // Mimic the native frame writer producing fresh bars even after a prior
    // overridden frame. Disabled restoration must use these new values.
    put(p+0x1113C,std::array<unsigned,2>{440+frame_calls,0});
    put(p+0x112B4,fitted);
}
struct Volume {float cotangent=0,inverse_aspect=0,near_plane=0,far_plane=0;const void *source=nullptr;};
static bool native_frustum(void *output,const void *camera,float near_plane,float far_plane)
{
    ++frustum_calls;const auto p=reinterpret_cast<std::uintptr_t>(camera);
    *static_cast<Volume *>(output)={get<float>(p+0x394),get<float>(p+0x390),near_plane,far_plane,camera};return true;
}
static bool contains(const Volume &v,float x,float y)
{return std::abs(x)*v.cotangent<=1&&std::abs(y)*v.cotangent<=v.inverse_aspect;}
namespace native_ultrawide
{
struct TestAccess
{
    static void stop(Runtime &r)
    {
        r.status_.store(Runtime::Status::unavailable);
        for(auto site:{Runtime::frame_rva,Runtime::aspect_rva,Runtime::frustum_rva})
        {MH_DisableHook(reinterpret_cast<void *>(r.base_+site));MH_RemoveHook(reinterpret_cast<void *>(r.base_+site));}
        Runtime::instance_=nullptr;
    }
};
}
template<class Callback> static void benchmark(const char *name,unsigned iterations,Callback callback)
{
    LARGE_INTEGER frequency{};QueryPerformanceFrequency(&frequency);
    std::array<double,5> samples{};
    for(unsigned i=0;i<1000;++i)callback();
    for(auto &sample:samples)
    {
        LARGE_INTEGER start{},end{};QueryPerformanceCounter(&start);
        for(unsigned i=0;i<iterations;++i)callback();
        QueryPerformanceCounter(&end);
        sample=double(end.QuadPart-start.QuadPart)*1.0e9/double(frequency.QuadPart)/iterations;
    }
    std::sort(samples.begin(),samples.end());
    std::printf("BENCH %s: median %.1f ns/call (%u calls, 5 batches)\n",name,samples[2],iterations);
}
int main(int argc,char **argv)
{
    for(const auto size:std::array<ultrawide::Dimensions,2>{{{3440,1440},{2560,1080}}})
    {
        require(ultrawide::supported(size),"both requested resolutions supported");
        require(std::abs(ultrawide::aspect(size)-float(size.width)/size.height)<0.00001f,"exact resolution aspect, not rounded 21:9");
    }
    for(const auto size:std::array<ultrawide::Dimensions,5>{{{1920,1080},{3840,2160},{0,0},{3440,0},{5120,1440}}})
        require(!ultrawide::supported(size),"unrequested/invalid resolutions preserve native behavior");
    for(float bad:{0.0f,-1.0f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
    {float cot=bad;require(!ultrawide::expand_visibility(0.42f,cot),"invalid visibility optic rejected");}
    image=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x7100000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    require(image!=0,"isolated native image allocated");
    // Original-shaped prologues execute through actual MinHook trampolines.
    bytes(image+0x160A940,{0x48,0x8B,0xC4,0x57,0x48,0x81,0xEC,0xB0,0,0,0,0xC5,0xF8,0x29,0x70,0xC8,
        0x48,0x81,0xC4,0xB0,0,0,0,0x5F});jump(image+0x160A958,reinterpret_cast<void *>(&native_frame));
    bytes(image+0x17B01C0,{0x40,0x53,0x48,0x83,0xEC,0x30,0x48,0x8B,0xDA,0x45,0x85,0xC0,0x74,0x5E,
        0x48,0x83,0xC4,0x30,0x5B});jump(image+0x17B01D3,reinterpret_cast<void *>(&native_aspect));
    bytes(image+0x17B022C,{0x48,0x83,0xC4,0x30,0x5B});jump(image+0x17B0231,reinterpret_cast<void *>(&native_aspect));
    bytes(image+0x17391F0,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x60,0x48,0x8B,0xFA,
        0x48,0x83,0xC4,0x60,0x5F});jump(image+0x1739202,reinterpret_cast<void *>(&native_frustum));
    caller(image+0x17AD65D,image+0x17B01C0);
    bytes(image+0x17AD662,{0xC5,0xF8,0x28,0xD8,0x48,0x83,0xC4,0x28,0xC3});
    bytes(image+0x160B398,{0x48,0x8B,0x84,0x24,0xC8,0,0,0,0x48,0x89,0x87,0x3C,0x11,0x01,0});
    bytes(image+0x160B250,{0x48,0x8B,0x0D,0xF9,0xBD,0x0D,0x05});
    bytes(image+0x149102,{0x49,0x8B,0x96,0x10,0x09,0x01,0,0x48,0x8D,0x8C,0x24,0x10,0x01,0,0,0xE8});
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(image),0x7100000);
    native_ultrawide::Runtime runtime;
    require(!runtime.install(image,false),"unverified game cannot activate hooks");
    bytes(image+0x160B250,{0x90});require(!runtime.install(image,true),"foreign cinematic patch rejected");
    bytes(image+0x160B250,{0x48});require(runtime.install(image,true),"all guarded native hooks install");
    // Replace only fixture call-site scaffolding after installation validation.
    caller(image+0x149111,image+0x17391F0);caller(image+0x1A3E649,image+0x17391F0);
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(image),0x7100000);
    const auto update=reinterpret_cast<Frame>(image+0x160A940);
    const auto main_view=reinterpret_cast<Frustum>(image+0x14910D);
    const auto job_view=reinterpret_cast<Frustum>(image+0x1A3E645);
    const auto direct_view=reinterpret_cast<Frustum>(image+0x17391F0);
    std::array<std::byte,0x13000> previous{},next{};alignas(16) std::array<std::byte,0x3F0> camera{},reflection{};
    const auto np=reinterpret_cast<std::uintptr_t>(next.data()),cp=reinterpret_cast<std::uintptr_t>(camera.data());
    put(cp+0x394,1.0f);put(cp+0x390,1440.0f/3440);
    const auto original_camera=camera;Volume volume{};
    require(!runtime.requested(),"master starts off");
    for(const auto size:std::array<ultrawide::Dimensions,2>{{{3440,1440},{2560,1080}}})
    {
        put(image+0x66E7048,size);runtime.request(false);update(previous.data(),next.data());
        require(get<std::uint64_t>(np+0x1113C)!=0,"off keeps fresh native bars");
        require(get<ultrawide::Dimensions>(image+0x66E7050).width<size.width,"off retains native aspect selection");
        runtime.request(true);update(previous.data(),next.data());
        require(get<std::uint64_t>(np+0x1113C)==0,"live-on clears current cutscene insets");
        require(get<ultrawide::Dimensions>(image+0x66E7050)==size,"live-on fits viewport to exact output dimensions");
        require(runtime.dimensions()==size,"UI sees actual output size");
        update(previous.data(),next.data());require(get<std::uint64_t>(np+0x1113C)==0,"enabled survives fresh native frame writes");
        require(std::abs(reinterpret_cast<Aspect>(image+0x17AD659)(nullptr,std::uint64_t(size.width)|(std::uint64_t(size.height)<<32),2)-16.0f/9)<0.00001f,"same query outside owned dimension callback stays native");
        require(main_view(&volume,camera.data(),0.25f,3000),"frustum return/float ABI preserved");
        require(volume.cotangent<1&&volume.near_plane==0.25f&&volume.far_plane==3000,"visibility expands but native depth limits remain");
        require(contains(volume,1.03f,0.43f)&&!contains(volume,1.1f,0.43f),"small corner guard band without disabling frustum culling");
        require(camera==original_camera,"real render projection and camera unchanged");
        direct_view(&volume,camera.data(),1,100);require(volume.cotangent==1,"unknown and secondary callers unchanged");
        put(image+0x6B18090,np);put(np+0x10910,cp);job_view(&volume,camera.data(),1,100);
        require(volume.cotangent<1,"main view camera job receives same margin");
        reflection=camera;job_view(&volume,reflection.data(),1,100);require(volume.cotangent==1,"reflection/job camera identity excluded");
        runtime.request(false);update(previous.data(),next.data());
        require(get<unsigned>(np+0x1113C)==440+frame_calls,"live-off restores current native insets, not stale saved values");
        main_view(&volume,camera.data(),1,100);require(volume.cotangent==1,"live-off restores original visibility checks");
    }
    runtime.request(true);put(image+0x66E7048,ultrawide::Dimensions{1920,1080});update(previous.data(),next.data());
    require(get<unsigned>(np+0x1113C)!=0,"resolution change to 16:9 bypasses ultrawide bars");
    main_view(&volume,camera.data(),1,100);require(volume.cotangent==1,"unsupported resolution bypasses visibility margin");
    put(image+0x66E7048,ultrawide::Dimensions{3440,1440});put(cp+0x3E0,std::byte{1});
    main_view(&volume,camera.data(),1,100);require(volume.cotangent==1,"orthographic camera untouched");
    put(cp+0x3E0,std::byte{0});put(cp+0x390,0.5625f);main_view(&volume,camera.data(),1,100);
    require(volume.cotangent==1,"non-ultrawide optic not expanded");
    const auto contract_checks=checks;
    if(argc==2&&std::strcmp(argv[1],"--benchmark")==0)
    {
        // Optional CPU-only measurements use the same real detours and call
        // sites as the contract checks. They are not game/GPU FPS benchmarks.
        camera=original_camera;reflection=camera;update(previous.data(),next.data());
        benchmark("enabled main view",50000,[&]{main_view(&volume,camera.data(),1,100);});
        benchmark("enabled main camera job",50000,[&]{job_view(&volume,camera.data(),1,100);});
        benchmark("excluded camera job",50000,[&]{job_view(&volume,reflection.data(),1,100);});
        benchmark("unrelated caller",50000,[&]{direct_view(&volume,camera.data(),1,100);});
        benchmark("enabled frame update",5000,[&]{update(previous.data(),next.data());});
        runtime.request(false);
        benchmark("disabled main view",50000,[&]{main_view(&volume,camera.data(),1,100);});
    }
    native_ultrawide::TestAccess::stop(runtime);VirtualFree(reinterpret_cast<void *>(image),0,MEM_RELEASE);
    std::printf("Ultrawide: %u native hook, live-toggle, aspect and visibility checks passed\n",contract_checks);
}
