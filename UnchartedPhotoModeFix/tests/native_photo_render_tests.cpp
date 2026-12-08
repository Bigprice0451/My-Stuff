#include "../src/native_photo_dof.hpp"
#include "../src/native_photo_frames.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

static unsigned checks=0,draws=0;
static void require(bool ok,const char *message){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
template<class T>static void put(std::uintptr_t p,const T &v){std::memcpy(reinterpret_cast<void *>(p),&v,sizeof(v));}
template<class T>static T get(std::uintptr_t p){T v{};std::memcpy(&v,reinterpret_cast<void *>(p),sizeof(v));return v;}
static std::vector<photo_frame::Quad> drawn;
static void *expected_context=nullptr;
static void capture_draw(void *context,const photo_frame::Quad *quad,float alpha)
{require(context==expected_context&&alpha==0.75f,"native draw arguments/float ABI preserved");++draws;drawn.push_back(*quad);}
static void original_setup(void *frame){put(reinterpret_cast<std::uintptr_t>(frame)+0x109D8,std::uint8_t{0});}
namespace native_photo_dof
{
struct TestAccess
{
    static void initialize(Runtime &r,std::uintptr_t base){r.base_=base;r.original_=original_setup;Runtime::instance_=&r;}
    static void setup(void *frame){Runtime::setup(frame);}
};
}
int main()
{
    using namespace photo_frame;
    require(find_profile("elsewhere/henna")==-1&&find_profile("photo-mode-frames/unknown")==-1,"unknown textures have no profile");
    require(find_profile("photo-mode-frames/Updates/henna.dds")==8,"native and updated art resolve by asset name");
    for(unsigned p=0;p<profiles.size();++p)
    {
        require(make_layout(p,1920,1080).count==0&&make_layout(p,1280,1024).count==0,"normal aspect is unchanged");
        for(const auto size:std::array<std::array<unsigned,2>,3>{{{3440,1440},{2560,1080},{5120,1440}}})
        {
            auto layout=make_layout(p,size[0],size[1]);
            if(profiles[p].extension==Extension::solid_bars){require(layout.count==0,"solid cinema bars need no correction");continue;}
            require(layout.count==3||layout.count==7,"bounded number of native quads");
            float end=0;
            for(unsigned i=0;i<layout.count;++i)
            {
                const auto &s=layout.strips[i];
                require(std::abs(s.left-end)<1e-5f&&s.right>s.left&&s.source_left>=0&&s.source_left<=1&&s.source_right>=0&&s.source_right<=1,"full contiguous coverage with valid UVs");
                end=s.right;
                if(i==0||i+1==layout.count||profiles[p].extension==Extension::reflected_border)
                {
                    const float physical=(s.right-s.left)*size[0]/size[1];
                    const float source=std::abs(s.source_right-s.source_left)*16/9;
                    require(std::abs(physical-source)<0.0001f,"decoration keeps original proportions");
                }
            }
            require(std::abs(end-1)<1e-5f,"frame covers full ultrawide width");
        }
    }
    require(make_layout(-1,3440,1440).count==0&&make_layout(0,3440,0).count==0&&make_layout(0,10000,1000).count==0,"invalid/unsupported dimensions fail unchanged");
    Quad q{};constexpr std::array<float,4> xs{0,1280,1280,0},ys{0,0,720,720},us{0,1,1,0},vs{1,1,0,0};
    for(unsigned i=0;i<4;++i){q.vertices[i]={xs[i],ys[i],0,us[i],vs[i],{}};q.vertices[i].rest.fill(0.8f);}
    require(native_fullscreen(q),"native fullscreen geometry recognized");
    const auto part=slice(q,make_layout(6,3440,1440).strips[0]);
    require(part.vertices[0].rest==q.vertices[0].rest&&part.vertices[2].v==q.vertices[2].v&&q.vertices[1].x==1280,"slice preserves alpha/attributes and input quad");
    auto wrong=q;wrong.vertices[0].x=1;require(!native_fullscreen(wrong),"unexpected crop/geometry bypassed");

    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x7100000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    require(base!=0,"isolated fixture image allocation");
    std::array<std::byte,0x700> config{},resource{};std::array<std::byte,48> table{};
    std::array<char,128> name{};std::strcpy(name.data(),"photo-mode-frames/photo-frame-ndi");
    const auto address=[](auto &v){return reinterpret_cast<std::uintptr_t>(v.data());};
    put(base+0x3EC258C,std::uint8_t{1});put(base+0x66E7050,std::array<std::uint32_t,2>{3440,1440});
    put(base+0x3EC26A4,3);put(base+0x3EC26A0,1);
    put(base+native_photo_camera::layout::config_ref,native_photo_camera::AssetReference{address(config),address(resource),9,1});
    put(address(resource)+0x58,9u);put(address(config)+0x418,2u);put(address(config)+0x420,address(table));put(address(table)+24+8,address(name));
    std::uintptr_t context=0;expected_context=&context;
    // Real MinHook detour round trip, with an isolated native-shaped prologue
    // and the exact native call-site return address. No game process is opened.
    const std::uint8_t entry[]={0x48,0x81,0xEC,0xF8,0x02,0x00,0x00,0x48,0x8B,0x05,0x2A,0xFC,0x92,0x01,
        0x48,0x81,0xC4,0xF8,0x02,0x00,0x00,0x48,0xB8};
    std::memcpy(reinterpret_cast<void *>(base+0x16C4F40),entry,sizeof(entry));
    put(base+0x16C4F40+sizeof(entry),reinterpret_cast<std::uintptr_t>(&capture_draw));
    put(base+0x16C4F40+sizeof(entry)+8,std::uint16_t{0xE0FF});
    const std::uint8_t caller[]={0x48,0x83,0xEC,0x28,0xE8,0xD5,0x2B,0xAA,0,0x48,0x83,0xC4,0x28,0xC3};
    std::memcpy(reinterpret_cast<void *>(base+0xC22362),caller,sizeof(caller));
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(base),0x7100000);
    native_photo_frames::Runtime frames;
    require(!frames.install(base,false),"unverified executable never hooked");
    require(frames.install(base,true),"guarded native draw hook installs in fixture");
    using Draw=void (*)(void *,const Quad *,float);const auto invoke=reinterpret_cast<Draw>(base+0xC22362);
    invoke(&context,&q,0.75f);require(draws==1&&drawn.back().vertices[1].x==1280,"default-off calls original once unchanged");
    frames.set(true);drawn.clear();draws=0;invoke(&context,&q,0.75f);
    require(draws==3&&drawn.back().vertices[1].x==1280,"enabled frame draws native full-width pieces");
    drawn.clear();draws=0;reinterpret_cast<Draw>(base+0x16C4F40)(&context,&q,0.75f);
    require(draws==1,"non-photo frame caller including logo bypasses correction");
    context=1;draws=0;invoke(&context,&q,0.75f);require(draws==1,"unexpected native batching mode bypassed safely");context=0;
    put(base+0x3EC258C,std::uint8_t{0});draws=0;invoke(&context,&q,0.75f);require(draws==1,"outside Photo Mode original rendering retained");
    put(base+0x3EC258C,std::uint8_t{1});put(address(resource)+0x58,10u);draws=0;invoke(&context,&q,0.75f);require(draws==1,"stale asset generation bypassed");
    MH_DisableHook(reinterpret_cast<void *>(base+0x16C4F40));MH_RemoveHook(reinterpret_cast<void *>(base+0x16C4F40));

    photo_dof::Input input{true,true,7,1,0.5f,0.101531535f,20};
    require(photo_dof::resolve(input)==photo_dof::Decision::enable,"observed broken native frame is eligible for DOF");
    input.photo_active=false;require(photo_dof::resolve(input)==photo_dof::Decision::preserve,"gameplay/cutscenes outside photo unchanged");input.photo_active=true;
    input.requested=false;require(photo_dof::resolve(input)==photo_dof::Decision::disable,"user off always wins");input.requested=true;
    input.post_mask=1;require(photo_dof::resolve(input)==photo_dof::Decision::disable,"missing post pass is not force-enabled");input.post_mask=7;
    input.strength=0;require(photo_dof::resolve(input)==photo_dof::Decision::disable,"zero blur remains zero");input.strength=1;
    input.focus=std::numeric_limits<float>::quiet_NaN();require(photo_dof::resolve(input)==photo_dof::Decision::preserve,"invalid lens does not write frame");
    std::array<std::byte,0x13000> frame{};const auto fp=address(frame);
    put(fp+0x1090C,7u);put(fp+0x127CC,20.0f);put(base+0x3EC2919,std::uint8_t{1});
    put(base+0x3EC293C,1.0f);put(base+0x3FE0F28,std::array<float,2>{0.5f,0.101531535f});
    native_photo_dof::Runtime dof;native_photo_dof::TestAccess::initialize(dof,base);
    native_photo_dof::TestAccess::setup(frame.data());
    require(get<std::uint8_t>(fp+0x109D8)==1&&get<float>(fp+0x127D8)==0.5f&&get<float>(fp+0x127CC)==20,"post-original switch repaired and camera focal length preserved");
    put(fp+0x114F6,std::uint8_t{0});native_photo_dof::TestAccess::setup(frame.data());
    require(get<std::uint8_t>(fp+0x109D8)==1,"alternate Photo Mode camera uses same requested lens");
    put(base+0x3EC2919,std::uint8_t{0});native_photo_dof::TestAccess::setup(frame.data());require(get<std::uint8_t>(fp+0x109D8)==0,"user disable reaches native render frame");
    VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
    std::printf("Photo renderer: %u isolated layout, policy and native-hook checks passed\n",checks);
}
