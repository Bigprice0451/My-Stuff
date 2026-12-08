#include "../src/native_cloth_stepper.hpp"
#include "../build/native_cloth_hook_fixture.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>

static void require(bool value,const char *why)
{ if(!value) { std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1); } }
template<class T> static void put(void *buffer,std::size_t offset,T value)
{ std::memcpy(static_cast<unsigned char *>(buffer)+offset,&value,sizeof(value)); }
static std::uintptr_t ptr(auto &value) { return reinterpret_cast<std::uintptr_t>(value.data()); }
static float native_delta=0;
static float native_getter() { return native_delta; }
static void *native_collider(void *,void *out,void *,void *,const cloth_pose::CollisionJoint *source,std::int32_t joint)
{
    if(source) std::memcpy(out,source+joint,32);
    else std::memset(out,0x55,32);
    return out;
}

namespace cloth_pose
{
struct StepperTestAccess
{
    inline static NativeStepper *runtime=nullptr;
    inline static std::uintptr_t game=0;
    inline static std::array<unsigned char,0x900> process{},data{},cloth{},parent{},parent_indirect{},clocks{},composite{};
    inline static std::int32_t collision_index=0;
    inline static unsigned original_calls=0,positive_steps=0;
    inline static bool expect_reset=false,wrong_caller=false;
    inline static HANDLE entered=nullptr,unblock=nullptr;
    inline static std::atomic<bool> check_pinned_anchor=false;
    inline static bool foreign_nested=false;
    using Call=float (*)();

    static float call(std::uintptr_t after)
    { return reinterpret_cast<Call>(game+after-9)(); }
    static void kick(void *)
    {
        ++original_calls;
        if(entered)
        {
            SetEvent(entered);
            require(WaitForSingleObject(unblock,5000)==WAIT_OBJECT_0,"test native callback unblocked");
        }
        if(check_pinned_anchor)
        {
            CollisionJoint out;
            NativeStepper::collider_hook(nullptr,&out,nullptr,parent.data(),nullptr,0);
            require(out.position[0]==123,"native callback retains its private collision snapshot across publication");
        }
        const float dt=call(0x1D3B786);
        if(expect_reset && dt>0)
        {
            require(*reinterpret_cast<std::uint8_t *>(cloth.data()+0x550)==1,"native reset request written at owning callback");
            require(*reinterpret_cast<std::uintptr_t *>(data.data()+0x248)==0x11111111,"previous argument substitutes current on discontinuity");
        }
        if(dt>0)
        {
            require(dt==1.0f/60.0f,"bounded native timestep");
            ++positive_steps;cloth[0x550]=0;
        }
    }
    static void post(void *)
    {
        if(foreign_nested)
        {
            require(call(0x1E5AC0D)==native_delta && call(0x1D3B786)==native_delta,"nested foreign process cannot inherit local cloth time");
            return;
        }
        foreign_nested=true;runtime->process(process.data()+16,true);foreign_nested=false;
        if(wrong_caller) require(call(0x1D3B886)==native_delta,"foreign getter stays native inside target scope");
        const auto local=call(0x1E5AC0D);
        require(local==native_delta || local==1.0f/60.0f,"composite collider timestep guarded");
        NativeStepper::kick_hook(cloth.data());
        NativeStepper::kick_hook(cloth.data()); // native reentry/warmup cannot create an unbounded loop
    }
    static void update(void *)
    {
        require(call(0x1F3EF39)==call(0x1F3F286),"both external collider native time sites agree");
        CollisionJoint out;
        NativeStepper::collider_hook(nullptr,&out,nullptr,parent.data(),nullptr,collision_index);
        if(collision_index==0 && runtime->states_[0].active)
            require(out.position[0]==123,"parent posed collision source copied");
    }
    static void prepare(NativeStepper &r)
    {
        runtime=&r;
        game=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x4000000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
        require(game!=0,"isolated native-callsite allocation");
        for(const auto &hook:native_cloth_hooks)
            std::memcpy(reinterpret_cast<void *>(game+hook.rva),hook.bytes.data(),hook.bytes.size());
        for(auto after:std::array<std::uintptr_t,5>{0x1D3B786,0x1F3EF39,0x1F3F286,0x1E5AC0D,0x1D3B886})
        {
            auto *code=reinterpret_cast<unsigned char *>(game+after-9);
            const unsigned char prefix[]{0x48,0x83,0xEC,0x28,0xE8};std::memcpy(code,prefix,5);
            put(code,5,static_cast<std::int32_t>(0x1897030-after));
            const unsigned char suffix[]{0x48,0x83,0xC4,0x28,0xC3};std::memcpy(code+9,suffix,5);
        }
        FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(game),0x4000000);
        require(r.install(game,0x4000000),"five exact original prologues install through real MinHook");
        require(r.snapshot().installed,"installed transaction published");
        put(reinterpret_cast<void *>(game),0x3EC258C,std::uint8_t{1});
        put(reinterpret_cast<void *>(game),0x37E0250,ptr(clocks));put(reinterpret_cast<void *>(game),0x3FE1088,ptr(clocks));
        put(clocks.data(),0,game+0x28FB968);
        for(unsigned i=0;i<3;++i) put(clocks.data(),0xA0+i*0x70,std::int16_t{1});
        put(process.data(),0,game+0x2BAF780);put(process.data(),0xBC,std::uint32_t{2});put(process.data(),0x1A8,ptr(data));
        put(process.data(),0x238,ptr(composite));put(composite.data(),8,ptr(process));
        put(composite.data(),0x140,std::uint32_t{1});put(composite.data(),0x148,ptr(cloth));
        put(cloth.data(),0x540,ptr(process));put(parent.data(),0xBC,std::uint32_t{1});put(parent_indirect.data(),8,ptr(parent));
        put(parent.data(),0x1A8,ptr(parent));
        put(process.data(),0x4E0,ptr(parent_indirect));put(process.data(),0x4E8,std::uint32_t{1});
        put(data.data(),0x240,std::uintptr_t{0x11111111});put(data.data(),0x248,std::uintptr_t{0x22222222});
        r.kick_=&kick;r.post_=&post;r.update_=&update;r.dt_=&native_getter;r.collider_=&native_collider;
    }
    static void run()
    {
        NativeStepper r;prepare(r);
        NativeStepper::Ticket ticket{ptr(process),ptr(data),ptr(cloth),ptr(parent),ptr(parent),2,1,7,3,109};
        auto fill=[](NativeStepper::Anchors &a) { a.parent_present[0]=true;a.parent[0].position[0]=123;return true; };
        r.publish(0,ticket,fill);
        const auto clocks_before=clocks;
        expect_reset=true;wrong_caller=true;
        r.process(process.data(),false);r.process(process.data(),true);
        require(positive_steps==1,"one local step per native post callback");
        require(*reinterpret_cast<std::uintptr_t *>(data.data()+0x248)==0x22222222,"previous buffer pointer restored after callback");
        require(r.snapshot().reset_steps==1,"native reset completion observed");
        expect_reset=false;
        for(unsigned i=1;i<60;++i)
        {
            r.publish(0,ticket,fill);r.process(process.data(),false);r.process(process.data(),true);
        }
        require(positive_steps==60 && r.snapshot().local_steps==60,"persistent same-pose publication never restarts step budget");
        r.process(process.data(),true);
        require(positive_steps==60,"settled cloth stops consuming local steps");
        require(clocks==clocks_before,"all native clock bytes unchanged");
        ++ticket.epoch;ticket.pose=4;r.publish(0,ticket,fill);expect_reset=true;
        collision_index=700;r.process(process.data(),false);expect_reset=false;r.process(process.data(),true);
        require(positive_steps==60 && r.snapshot().missing_joint==700,"missing posed collider suppresses local physics");
        collision_index=0;expect_reset=true;r.process(process.data(),false);r.process(process.data(),true);
        require(positive_steps==61,"next fully known collider pass may settle new pose");
        r.release();require(r.needs_release_observation(),"release retains reset ticket after pose disable");
        expect_reset=false;r.process(process.data(),true);
        require(positive_steps==61,"release never resets against still-posed current matrices");
        r.native_hierarchy_completed(ptr(data));
        native_delta=1.0f/60.0f;*reinterpret_cast<std::uint8_t *>(game+0x3EC258C)=0;expect_reset=true;
        // The real resumed callback supplies one original native positive step.
        r.post_=[](void *) { NativeStepper::kick_hook(cloth.data()); };
        r.process(process.data(),true);
        require(positive_steps==62 && !r.needs_release_observation(),"native resume resets once with restored current==previous");
        require(r.snapshot().local_steps==61,"native resumed time is never counted as overridden local time");
        r.release();r.release();
        require(!r.needs_release_observation(),"repeated inactive synchronization cannot resurrect completed reset");
        require(*reinterpret_cast<std::uintptr_t *>(data.data()+0x248)==0x22222222,"release reset preserves previous pointer");
        require(clocks==clocks_before,"release never modifies world clocks");
        native_delta=0;*reinterpret_cast<std::uint8_t *>(game+0x3EC258C)=1;
        ++ticket.epoch;ticket.pose=5;r.publish(0,ticket,fill);
        entered=CreateEventW(nullptr,TRUE,FALSE,nullptr);unblock=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        HANDLE released=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        require(entered && unblock && released,"barrier fixture events");
        std::thread consumer([&] { r.process(process.data(),true); });
        require(WaitForSingleObject(entered,5000)==WAIT_OBJECT_0,"native consumer entered under gate");
        require(TryAcquireSRWLockExclusive(&r.lock_)!=0,"native call holds no stepper lock during animation reentry");
        ReleaseSRWLockExclusive(&r.lock_);
        r.publish(0,ticket,[](NativeStepper::Anchors &a) { a.parent_present[0]=true;a.parent[0].position[0]=789;return true; });
        check_pinned_anchor=true;
        std::thread releaser([&] { r.release();SetEvent(released); });
        require(WaitForSingleObject(released,40)==WAIT_TIMEOUT,"release waits for complete native callback");
        SetEvent(unblock);consumer.join();releaser.join();
        require(WaitForSingleObject(released,0)==WAIT_OBJECT_0,"release completes after native callback");
        CloseHandle(entered);CloseHandle(unblock);CloseHandle(released);entered=unblock=nullptr;
        check_pinned_anchor=false;
        require(r.needs_release_observation(),"concurrent release leaves restore ticket");
        r.native_hierarchy_completed(ptr(data));
        expect_reset=true;r.process(process.data(),true);
        require(!r.needs_release_observation(),"still-frozen native pose reset completes without scene time");
        ++ticket.epoch;r.publish(0,ticket,fill);
        put(clocks.data(),0x80,0.1f);
        const auto previous_count=positive_steps;
        expect_reset=false;r.process(process.data(),false);r.process(process.data(),true);
        require(positive_steps==previous_count,"unexpected native thaw suppresses scoped pose physics");
        require(call(0x1D3B786)==0,"getter remains native outside all scopes");
        put(clocks.data(),0x80,0.0f);
        ticket.source=NativeStepper::Source::native_seek;ticket.pose=-1;
        ticket.epoch=0x100000007ULL;ticket.serial=0x200000009ULL;
        require(r.publish(0,ticket,fill),"explicit native seek accepts no custom pose index");
        require(!r.reset_acknowledged(0,ticket),"copied native anchors cannot acknowledge a reset");
        r.defer_local_time(true);expect_reset=false;
        const auto before_native=positive_steps;r.process(process.data(),true);
        require(positive_steps==before_native&&!r.reset_acknowledged(0,ticket),"deferred native seek remains pending without injected time");
        r.defer_local_time(false);expect_reset=true;r.process(process.data(),true);
        require(r.reset_acknowledged(0,ticket),"exact native solver first reset and local step acknowledge current seek");
        auto other=ticket;other.epoch=7;
        require(!r.reset_acknowledged(0,other),"64-bit epoch is not truncated");
        other=ticket;other.serial=9;
        require(!r.reset_acknowledged(0,other),"64-bit serial is not truncated");
        other=ticket;other.source=NativeStepper::Source::custom_pose;other.pose=3;
        require(!r.reset_acknowledged(0,other),"custom pose cannot satisfy native seek acknowledgement");
        ++ticket.serial;require(r.publish(0,ticket,fill),"next native seek starts one new budget");
        require(!r.reset_acknowledged(0,ticket),"preceding seek reset cannot satisfy next seek");
        r.process(process.data(),true);require(r.reset_acknowledged(0,ticket),"new native seek resets independently");
        auto invalid=ticket;invalid.pose=0;
        require(!r.publish(0,invalid,fill),"native source rejects a manufactured custom pose index");
        invalid=ticket;invalid.serial=0;
        require(!r.publish(0,invalid,fill),"zero native serial rejected before mutation");
        r.release();require(!r.reset_acknowledged(0,ticket),"release cannot retain a successful active acknowledgement");
        require(clocks==clocks_before,"native seek never writes world clock bytes");
        for(const auto &hook:native_cloth_hooks)
        {
            require(MH_DisableHook(reinterpret_cast<void *>(game+hook.rva))==MH_OK,"fixture hook disabled");
            require(MH_RemoveHook(reinterpret_cast<void *>(game+hook.rva))==MH_OK,"fixture hook removed");
        }
        r.instance_=nullptr;VirtualFree(reinterpret_cast<void *>(game),0,MEM_RELEASE);
        std::puts("Cloth stepper passed: exact scoped callers, unchanged clocks, bounded60 steps, reset/current history, known colliders, pose switch and deferred native resume.");
    }
};
}
int main() { cloth_pose::StepperTestAccess::run(); }
