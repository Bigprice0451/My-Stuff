#include "../src/cloth_pose_runtime.hpp"
#include "../build/native_cloth_hook_fixture.hpp"
#include <cstdio>
#include <cstdlib>

static void require(bool value,const char *why)
{ if(!value) { std::fprintf(stderr,"FAIL: %s\n",why); std::exit(1); } }
template<class T> static void put(void *buffer,std::size_t offset,T value)
{ std::memcpy(static_cast<unsigned char *>(buffer)+offset,&value,sizeof(value)); }
static std::uintptr_t ptr(auto &v) { return reinterpret_cast<std::uintptr_t>(v.data()); }
static unsigned calls=0;
static const cloth_pose::mapping::Rig *expected_rig=nullptr;
static body_pose::JointParams *original_inputs=nullptr;
static bool expect_follow=false;
static bool face_lod=false;
static std::array<cloth_pose::SolvedJoint,110> child_outputs{};
static void *native_evaluator(void *result,void *processing)
{
    ++calls;
    auto *inputs=*reinterpret_cast<body_pose::JointParams **>(static_cast<unsigned char *>(processing)+0x50);
    if(!expect_follow) require(inputs==original_inputs,"rejected/disabled calls preserve native pointer");
    else
    {
        require(inputs!=original_inputs,"private full named-joint workspace");
        require(inputs[0].values[8]==0,"root copied in model space");
        for(unsigned i=1;i<expected_rig->followers;++i)
        {
            const auto parent=expected_rig->parent[i];
            const float expected=face_lod && parent>=377 && parent<626 ? 0.044f : parent*0.001f;
            if(std::abs(inputs[i].values[8]-expected)>=0.00001) std::fprintf(stderr,"rig %08x follower %u parent %u partial %u expected %.6f actual %.6f\n",expected_rig->identity,i,parent,face_lod,expected,inputs[i].values[8]);
            require(std::abs(inputs[i].values[8]-expected)<0.00001,"correct named-to-flat child mapping / frozen face offset");
        }
        for(unsigned i=expected_rig->followers;i<expected_rig->count;++i)
            require(!std::memcmp(inputs+i,original_inputs+i,sizeof(*inputs)),"all simulated input bytes preserved");
        inputs[expected_rig->count-1].values[8]=42; // Native writable-workspace side effect.
    }
    for(unsigned i=0;i<expected_rig->count;++i)
    {
        auto &m=child_outputs[i+1].values;
        std::fill(std::begin(m),std::end(m),0.0f);
        m[0]=m[5]=m[10]=m[12]=m[13]=m[14]=1;
        m[3]=inputs[i].values[8];m[7]=inputs[i].values[9];m[11]=inputs[i].values[10];
    }
    return result;
}

namespace cloth_pose
{
// Existing NativeStepper friend seam replaces engine bodies only in this
// isolated process. Actual five MinHook sites and exact GetDt return-address
// guards remain active, so a missing defer cannot hide behind a zero counter.
struct StepperTestAccess
{
    inline static std::uintptr_t game=0;
    inline static void *cloth=nullptr;
    inline static unsigned positive_steps=0;
    static float get_dt() { return 0; }
    static void kick(void *value)
    {
        const auto dt=reinterpret_cast<float (*)()>(game+0x1D3B786-9)();
        if(dt>0)
        {
            require(dt==1.0f/60.0f,"editor cloth step uses bounded native timestep");
            ++positive_steps;static_cast<unsigned char *>(value)[0x550]=0;
        }
    }
    static void post(void *) { NativeStepper::kick_hook(cloth); }
    static void update(void *) {}
    static void prepare_image(std::uintptr_t base)
    {
        game=base;
        for(const auto &hook:native_cloth_hooks)
            std::memcpy(reinterpret_cast<void *>(base+hook.rva),hook.bytes.data(),hook.bytes.size());
        for(auto after:std::array<std::uintptr_t,4>{0x1D3B786,0x1F3EF39,0x1F3F286,0x1E5AC0D})
        {
            auto *code=reinterpret_cast<unsigned char *>(base+after-9);
            const unsigned char prefix[]{0x48,0x83,0xEC,0x28,0xE8};std::memcpy(code,prefix,5);
            put(code,5,static_cast<std::int32_t>(0x1897030-after));
            const unsigned char suffix[]{0x48,0x83,0xC4,0x28,0xC3};std::memcpy(code+9,suffix,5);
        }
        FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(base),0x4000000);
    }
    static void replace_originals(void *owned_cloth)
    {
        cloth=owned_cloth;
        auto &r=*NativeStepper::instance_;
        r.dt_=&get_dt;r.kick_=&kick;r.post_=&post;r.update_=&update;
    }
    static void step(void *process) { NativeStepper::instance_->process(process,true); }
    static void cleanup()
    {
        for(const auto &hook:native_cloth_hooks)
        {
            require(MH_DisableHook(reinterpret_cast<void *>(game+hook.rva))==MH_OK,"preview fixture hook disabled");
            require(MH_RemoveHook(reinterpret_cast<void *>(game+hook.rva))==MH_OK,"preview fixture hook removed");
        }
        NativeStepper::instance_=nullptr;
    }
};
}
int main()
{
    const auto game=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x4000000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    require(game!=0,"isolated clock fixture allocation");
    std::array<unsigned char,0x300> clocks{};
    put(reinterpret_cast<void *>(game),0x3EC258C,std::uint8_t{1});
    put(reinterpret_cast<void *>(game),0x37E0250,ptr(clocks));
    put(reinterpret_cast<void *>(game),0x3FE1088,ptr(clocks));
    put(clocks.data(),0,game+0x28FB968);
    for(unsigned i=0;i<3;++i) put(clocks.data(),0xA0+i*0x70,std::int16_t{1});
    cloth_pose::Runtime runtime;
    require(runtime.initialize(game),"observer initialized");
    cloth_pose::StepperTestAccess::prepare_image(game);
    require(runtime.install_physics(game,0x4000000),"preview fixture installs exact native cloth hooks");
    std::array<unsigned char,0x600> player{},parent_data{},parent_hierarchy{},processing{},context{};
    std::array<cloth_pose::SolvedJoint,206> outputs{};
    constexpr std::array<unsigned,8> starts{0,205,267,305,377,460,567,626};
    constexpr std::array<unsigned,8> counts{205,62,38,72,83,107,59,25};
    put(player.data(),0xBC,std::uint32_t{9});
    put(player.data(),0x1A8,ptr(parent_data));
    for(unsigned i=0;i<4;++i) put(parent_data.data(),0x1C0+(i*5)*4,1.0f);
    put(context.data(),0x10,ptr(parent_data)+0x1C0);
    put(processing.data(),8,ptr(context)); put(processing.data(),0x28,ptr(parent_hierarchy));
    put(processing.data(),0x38,ptr(parent_hierarchy)+64); put(processing.data(),0x58,ptr(outputs));
    const cloth_pose::Owner owner{ptr(player),ptr(parent_data),ptr(parent_hierarchy),9};
    runtime.synchronize(true,owner,7,3,nullptr);
    auto capture=[&](unsigned segment)
    {
        put(parent_hierarchy.data(),64,static_cast<std::uint16_t>(starts[segment]));
        put(parent_hierarchy.data(),80,static_cast<std::uint16_t>(counts[segment]));
        for(unsigned i=0;i<counts[segment];++i)
        {
            auto &m=outputs[i+1].values;
            std::fill(std::begin(m),std::end(m),0.0f);
            m[0]=m[5]=m[10]=m[12]=m[13]=m[14]=1;
            m[3]=(starts[segment]+i)*0.001f;
        }
        runtime.observe_hierarchy(nullptr,processing.data());
    };
    capture(0);
    require(runtime.snapshot().verified_base==0,"selection alone is unverified");
    runtime.invoke_body_consumer(owner.data,6,3,[&] { runtime.mark_body_applied(); capture(0); return 0; });
    require(runtime.snapshot().verified_base==0,"stale consumer epoch rejected");
    runtime.invoke_body_consumer(owner.data,7,3,[&] { runtime.mark_body_applied(); capture(0); return 0; });
    for(unsigned s=1;s<8;++s) capture(s);
    require(runtime.snapshot().verified_base==1 && runtime.snapshot().segment_mask==255,"all current named segments captured");
    std::array<unsigned char,0x600> child{},child_data{},child_hierarchy{},child_context{},child_processing{},indirect{},parent_indirect{},composite{},cloth{};
    std::array<body_pose::JointParams,109> inputs{};
    for(auto &j:inputs) j={{1,1,1,123,0,0,0,1,7,8,9,456}};
    original_inputs=inputs.data();
    std::memcpy(child_data.data()+0x1C0,parent_data.data()+0x1C0,64);
    put(indirect.data(),8,ptr(child)); put(parent_indirect.data(),8,ptr(player));
    put(child.data(),0,game+0x2BAF780); put(child.data(),0xBC,std::uint32_t{10});
    put(child.data(),0x1A8,ptr(child_data)); put(child.data(),0x238,ptr(composite));
    put(child.data(),0x4E0,ptr(parent_indirect)); put(child.data(),0x4E8,std::uint32_t{9});
    put(child_data.data(),0x1A8,ptr(indirect)); put(child_data.data(),0x1B0,std::uint32_t{10});
    put(composite.data(),8,ptr(child)); put(composite.data(),0x140,std::uint32_t{1}); put(composite.data(),0x148,ptr(cloth));
    put(cloth.data(),0x540,ptr(child));
    put(child_context.data(),0x10,ptr(child_data)+0x1C0);
    put(child_processing.data(),8,ptr(child_context)); put(child_processing.data(),0x28,ptr(child_hierarchy));
    put(child_processing.data(),0x38,ptr(child_hierarchy)+64); put(child_processing.data(),0x50,ptr(inputs));
    put(child_processing.data(),0x58,ptr(child_outputs));
    put(child_data.data(),0x240,std::uintptr_t{0x11111111});put(child_data.data(),0x248,std::uintptr_t{0x22222222});
    cloth_pose::StepperTestAccess::replace_originals(cloth.data());
    int result=0;
    for(const auto &rig:cloth_pose::mapping::rigs)
    {
        // Each native child owns its own input cache. Reset the shared fixture between rig variants.
        for(auto &j:inputs) j={{1,1,1,123,0,0,0,1,7,8,9,456}};
        expected_rig=&rig;
        put(child_hierarchy.data(),4,rig.identity); put(child_hierarchy.data(),0x10,rig.count); put(child_hierarchy.data(),0x12,rig.count);
        put(child_hierarchy.data(),80,rig.count);
        const auto before=inputs;
        expect_follow=true;
        require(runtime.invoke_hierarchy(&result,child_processing.data(),native_evaluator)==&result,"original result returned");
        require(*reinterpret_cast<std::uintptr_t *>(child_processing.data()+0x50)==ptr(inputs),"scratch pointer restored");
        require(!std::memcmp(inputs.data(),before.data(),rig.followers*sizeof(inputs[0])),"owned follower cache remains pristine");
        require(inputs[rig.count-1].values[8]==42,"native unowned workspace writes survive");
    }
    require(runtime.snapshot().followers_applied==4 && runtime.snapshot().child_mask==15,"all four exact rig variants have matching owners");
    // The observed game LOD0x8F omits high face segments4..6. Those retained
    // native child face anchors must move rigidly with headb, not bind/reset.
    body_pose::JointParams native_headb{{1,1,1,0,0,0,0,1,0,0,0,0}};
    runtime.invoke_body_consumer(owner.data,7,3,[&] { runtime.mark_body_applied(&native_headb); capture(0); return 0; });
    for(unsigned s:{1u,2u,3u,7u}) capture(s);
    face_lod=true;
    for(const auto &rig:cloth_pose::mapping::rigs)
    {
        // Each native child owns its own input cache. Reset the shared fixture between rig variants.
        for(auto &j:inputs) j={{1,1,1,123,0,0,0,1,7,8,9,456}};
        expected_rig=&rig;
        put(child_hierarchy.data(),4,rig.identity); put(child_hierarchy.data(),0x10,rig.count); put(child_hierarchy.data(),0x12,rig.count);
        put(child_hierarchy.data(),80,rig.count);
        runtime.invoke_hierarchy(&result,child_processing.data(),native_evaluator);
    }
    require(runtime.snapshot().followers_applied==8,"all four rigs support native skipped face segments");
    expect_follow=false;
    put(child.data(),0x4E8,std::uint32_t{8});
    runtime.invoke_hierarchy(&result,child_processing.data(),native_evaluator);
    require(runtime.snapshot().followers_rejected==1,"stale parent generation fails closed");
    runtime.release();
    runtime.invoke_hierarchy(&result,child_processing.data(),native_evaluator);
    require(calls==10,"original called exactly once on all paths");

    // Editing clears stale solved matrices but retains the rigid follower path.
    // No local solver budget may restart until a committed edit has new native
    // body AND child output. Repeated Photo updates must never replenish it.
    put(child.data(),0x4E8,std::uint32_t{9});
    expected_rig=&cloth_pose::mapping::rigs[0];face_lod=false;
    put(child_hierarchy.data(),4,expected_rig->identity);
    put(child_hierarchy.data(),0x10,expected_rig->count);put(child_hierarchy.data(),0x12,expected_rig->count);
    put(child_hierarchy.data(),80,expected_rig->count);
    runtime.synchronize(true,owner,8,3,nullptr);
    runtime.synchronize_edit(10,true,nullptr);
    const auto clocks_before=clocks;
    auto fresh_parent=[&]
    {
        runtime.invoke_body_consumer(owner.data,8,3,[&] { runtime.mark_body_applied(); capture(0); return 0; });
        for(unsigned s=1;s<8;++s) capture(s);
    };
    auto follow_and_step=[&]
    {
        runtime.invoke_hierarchy(&result,child_processing.data(),native_evaluator);
        cloth_pose::StepperTestAccess::step(child.data());
    };
    expect_follow=false;follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==0,"drag start cannot settle with stale captured body");
    fresh_parent();expect_follow=true;
    const auto followers_before=runtime.snapshot().followers_applied;
    for(unsigned revision=10;revision<14;++revision)
    {
        runtime.synchronize_edit(revision,true,nullptr);fresh_parent();follow_and_step();
    }
    require(runtime.snapshot().followers_applied==followers_before+4,"rigid child followers remain active during drag preview");
    require(cloth_pose::StepperTestAccess::positive_steps==0 && runtime.physics_snapshot().local_steps==0,
            "dragging never publishes a positive local cloth step");
    runtime.synchronize_edit(13,false,nullptr);
    require(runtime.snapshot().segment_mask==0,"mouse-up invalidates previous preview capture");
    expect_follow=false;follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==0,"commit waits for fresh native solved output");
    fresh_parent();expect_follow=true;follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==1,"unchanged geometry revision on mouse-up starts settling once");
    for(unsigned i=1;i<60;++i)
    {
        runtime.synchronize(true,owner,8,3,nullptr);runtime.synchronize_edit(13,false,nullptr);follow_and_step();
    }
    require(cloth_pose::StepperTestAccess::positive_steps==60,"repeated same committed edit respects full sixty-step budget");
    follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==60,"settled edit remains stopped");
    runtime.synchronize_edit(14,true,nullptr);
    expect_follow=false;follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==60,"drag after prior settlement defers pending native reset before fresh parent capture");
    require(cloth[0x550]==0 && *reinterpret_cast<std::uintptr_t *>(child_data.data()+0x248)==0x22222222,
            "deferred reset preserves native reset byte and previous-buffer history");
    fresh_parent();expect_follow=true;follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==60,"starting another drag stops already-settled simulation");
    runtime.synchronize_edit(14,false,nullptr);fresh_parent();follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==61,"next committed edit receives one fresh bounded budget");
    require(clocks==clocks_before,"preview, commit and settlement never change world-clock bytes");
    require(*reinterpret_cast<std::uintptr_t *>(child_data.data()+0x248)==0x22222222,"edit discontinuity restores native previous buffer pointer");
    runtime.synchronize_edit(15,true,nullptr);
    runtime.release();
    expect_follow=false;follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==62,"Photo release clears drag deferral and completes pending reset after native hierarchy");
    follow_and_step();
    require(cloth_pose::StepperTestAccess::positive_steps==62,"released preview cannot resurrect its settling budget");
    require(clocks==clocks_before,"release of a deferred drag preserves all scene-clock bytes");
    cloth_pose::StepperTestAccess::cleanup();
    VirtualFree(reinterpret_cast<void *>(game),0,MEM_RELEASE);
    std::puts("Cloth followers passed: accepted body tokens, full named scratch, four maps, native sim writes, pointer/cache restore, generation guards, active drag followers with zero physics steps, commit-only bounded settlement and unchanged world clocks.");
}
