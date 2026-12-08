#include "../src/photo_playback_runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <future>
#include <chrono>

static unsigned checks=0,resumes=0;
static bool resume_ready=true;
static std::function<void()> on_release;
static void require(bool value,const char *name)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",name);std::exit(1);}}
static void before_resume(){++resumes;if(on_release)on_release();}
static bool prepare_resume(){return resume_ready;}
class Fixture
{
public:
    Fixture()
    {
        image=static_cast<unsigned char *>(VirtualAlloc(nullptr,0x4000000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        clocks=static_cast<unsigned char *>(VirtualAlloc(nullptr,0x1000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        require(image && clocks,"allocate isolated Photo adapter");
        base=reinterpret_cast<std::uintptr_t>(image);
        *reinterpret_cast<std::uintptr_t *>(clocks)=base+0x28FB968;
        *reinterpret_cast<std::uintptr_t *>(image+0x37E0250)=reinterpret_cast<std::uintptr_t>(clocks);
        *reinterpret_cast<std::uintptr_t *>(image+0x3FE1088)=reinterpret_cast<std::uintptr_t>(clocks);
        for(unsigned i=0;i<9;++i)pause(i)=3; // Other pause owners must survive.
    }
    ~Fixture(){VirtualFree(clocks,0,MEM_RELEASE);VirtualFree(image,0,MEM_RELEASE);}
    void enter()
    {
        const auto before=runtime.before_update(base);
        image[0x3EC258C]=1;image[0x3EC2593]=1;
        for(unsigned i:{0,1,2,5})++pause(i);
        require(!runtime.after_update(base,before,true,false,before_resume),"entry establishes only its native pause ownership");
        require(runtime.status()==1,"entry is paused");
    }
    bool update(bool space,bool request_pause=false,bool allow_space=true,bool controls=true)
    {
        native_photo_callback::Scope scope(native_photo_callback::Kind::update);
        return runtime.after_update(base,runtime.before_update(base),controls,space,before_resume,request_pause,allow_space,prepare_resume);
    }
    std::int16_t &pause(unsigned i){return *reinterpret_cast<std::int16_t *>(clocks+0xA0+i*0x70);}
    void verify(unsigned owned_count)
    {
        for(unsigned i=0;i<9;++i)
            require(pause(i)==static_cast<int>((i<3 || i==5) ? owned_count : 3),"unrelated pause contributions preserved");
    }
    unsigned char *image=nullptr,*clocks=nullptr;
    std::uintptr_t base=0;
    photo_playback::Runtime runtime;
};
int main()
{
    Fixture fixture;fixture.enter();fixture.verify(4);
    require(fixture.update(true),"fresh Space resumes normally");fixture.verify(3);
    require(resumes==1 && fixture.runtime.status()==2,"resume callback runs before clock release");
    require(fixture.update(false,true,false),"explicit rewind request freezes a playing scene");fixture.verify(4);
    require(resumes==1 && fixture.runtime.status()==1,"pause-only request never invokes resume callback");
    require(!fixture.update(false,true,false),"repeated pause request is idempotent");fixture.verify(4);
    require(!fixture.update(true,false,false),"rewind consumes Space while staying paused");
    require(!fixture.update(true,false,true),"held consumed Space cannot become a new resume edge");
    require(!fixture.update(false),"release rearms ordinary Space");
    require(fixture.update(true),"later fresh Space resumes");fixture.verify(3);
    require(!fixture.update(false),"release after ordinary resume");
    const auto manager=*reinterpret_cast<std::uintptr_t *>(fixture.image+0x3FE1088);
    *reinterpret_cast<std::uintptr_t *>(fixture.image+0x3FE1088)=manager+16;
    require(!fixture.update(false,true,false),"changed clock alias rejects pause request");fixture.verify(3);
    *reinterpret_cast<std::uintptr_t *>(fixture.image+0x3FE1088)=manager;
    require(fixture.update(false,true,false),"valid clock snapshot can freeze after alias recovery");fixture.verify(4);
    require(!fixture.update(true,true,true),"pause-only request dominates simultaneous Space on a paused scene");fixture.verify(4);
    require(!fixture.update(true,false,true),"dominated key remains consumed");
    require(!fixture.update(false,false,true,false),"focus loss invalidates key eligibility");
    require(!fixture.update(true),"focus regain with held Space cannot resume");fixture.verify(4);
    fixture.update(false);require(fixture.update(true),"fresh focus release and press restores normal playback");fixture.verify(3);
    require(resumes==3,"resume callback called exactly for the three successful resumes");
    require(fixture.update(false,true,false),"freeze before resume readiness check");fixture.verify(4);
    resume_ready=false;
    require(!fixture.update(true),"failed native resume preparation keeps Photo paused");fixture.verify(4);
    require(resumes==3 && fixture.runtime.status()==1,"failed preparation keeps frozen overrides and ownership");
    resume_ready=true;
    require(!fixture.update(true),"failed preparation consumes the Space edge");
    fixture.update(false);require(fixture.update(true),"fresh request resumes after preparation succeeds");fixture.verify(3);
    require(resumes==4,"only successful preparation releases frozen overrides");
    {
        Fixture blocked;
        const auto before=blocked.runtime.before_update(blocked.base);
        blocked.image[0x3EC258C]=1;blocked.image[0x3EC2593]=1;
        for(unsigned i:{0,1,2,5})++blocked.pause(i);
        require(!blocked.runtime.after_update(blocked.base,before,false,false,nullptr,false,false),
            "blocked adapter frame still observes native Photo entry without clock mutation");
        require(blocked.runtime.status()==1,"blocked entry retains usable native pause ownership");
        blocked.verify(4);
        blocked.update(false);
        require(blocked.update(true),"later authorized Space resumes after blocked entry observation");
        blocked.verify(3);
    }
    {
        Fixture exiting;exiting.enter();
        on_release=[&]{native_photo_callback::ExitFence forced_exit;};
        require(!exiting.update(true),"forced exit during release revokes the pending clock commit");
        exiting.verify(4);
        on_release={};exiting.update(false);
        require(exiting.update(true),"fresh authorized callback may resume after a completed nonmutating exit fixture");
        exiting.verify(3);
    }
    {
        Fixture changed;changed.enter();
        on_release=[&]{++changed.pause(0);};
        require(!changed.update(true),"a changed pause owner during release rejects the entire clock commit");
        require(changed.pause(0)==5&&changed.pause(1)==4&&changed.image[0x3EC2593]==1,
            "late snapshot failure preserves all native pause contributions and ownership");
        on_release={};
    }
    {
        Fixture observed;observed.enter();
        std::promise<void> entered,continue_release;
        auto release_ready=continue_release.get_future();
        on_release=[&]{entered.set_value();release_ready.wait();};
        auto pending=std::async(std::launch::async,[&]{return observed.update(true);});
        require(entered.get_future().wait_for(std::chrono::seconds(2))==std::future_status::ready,
            "resume reaches its consumer barrier on an authorized native worker");
        require(!observed.runtime.after_update(observed.base,observed.runtime.before_update(observed.base),
            false,false,nullptr,false,false),"busy callback can observe state while a consumer barrier waits");
        observed.runtime.invalidate_input();
        continue_release.set_value();
        require(!pending.get(),"a later observation or focus change invalidates the waiting toggle plan");
        observed.verify(4);
        on_release={};observed.update(false);
        require(observed.update(true),"fresh Space works after the concurrent observation completes");
        observed.verify(3);
    }
    std::printf("Photo playback runtime: %u checks passed (explicit rewind pause, Space consumption, ownership and focus).\n",checks);
}
