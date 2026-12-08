#include "../src/native_cloth_stepper.hpp"
#include "../build/native_cloth_hook_fixture.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>

static void require(bool value,const char *why){if(!value){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
template<class T>static void put(auto &buffer,unsigned offset,T value){std::memcpy(reinterpret_cast<std::byte *>(buffer.data())+offset,&value,sizeof(value));}
static std::uintptr_t ptr(auto &buffer){return reinterpret_cast<std::uintptr_t>(buffer.data());}
namespace cloth_pose
{
struct StepperTestAccess
{
    static void connect(NativeStepper &stepper,accessory::Runtime &accessories,void (*kick)(void *))
    {stepper.set_accessories(&accessories);stepper.kick_=kick;stepper.dt_=[]{return .25f;};}
    static void kick(void *cloth){NativeStepper::kick_hook(cloth);}
};
}
namespace accessory
{
    struct Child
    {
        std::array<std::byte,0x900> process{},data{},cloth{},hierarchy{},composite{};
        std::array<std::array<std::byte,32>,3> wrappers{};
        std::array<body_pose::JointParams,109> inputs{};
        std::array<std::byte,128> processing{},context{};
        std::array<std::uint16_t,16> segment{};
    };
struct TestAccess
{
    inline static Runtime runtime;
    inline static cloth_pose::NativeStepper stepper;
    inline static std::array<Child,3> children;
    inline static std::array<std::byte,0x900> parent{},parent_data{},parent_hierarchy{},indirect{},clocks{};
    inline static std::array<std::byte,128> parent_processing{},parent_context{};
    inline static std::array<std::uint16_t,16> parent_segment{};
    inline static std::array<std::array<float,16>,206> solved{};
    inline static std::array<std::byte,788> upload{};
    inline static std::uintptr_t game=0;
    inline static unsigned observed=0,kicks=0;
    inline static bool expect_hold=true,nested=false,replace_during_kick=false;
    inline static HANDLE entered=nullptr,unblock=nullptr;
    static float dt(){return reinterpret_cast<float(*)()>(game+0x1D3B786-9)();}
    static void copy(const void *source,void *,void *destination){std::memcpy(destination,source,788);}
    static void kick(void *raw)
    {
        ++kicks;
        if(entered){SetEvent(entered);require(WaitForSingleObject(unblock,5000)==WAIT_OBJECT_0,"callback unblocked");}
        require(TryAcquireSRWLockExclusive(&runtime.gate_)!=0,"no accessory gate held across native callback");
        ReleaseSRWLockExclusive(&runtime.gate_);
        require(dt()==(expect_hold?.0f:.25f),"only the held native kick loses its local timestep");
        if(!nested)
        {
            nested=true;const bool previous=expect_hold;expect_hold=false;
            cloth_pose::StepperTestAccess::kick(parent.data());expect_hold=previous;nested=false;
        }
        if(raw==parent.data())return;
        auto *cloth=static_cast<std::byte *>(raw);
        if(replace_during_kick)
        {
            std::uintptr_t wrapper=0;std::memcpy(&wrapper,cloth+0x750,8);
            const std::uintptr_t replaced=0x912345;
            std::memcpy(reinterpret_cast<void *>(wrapper+0x18),&replaced,8);
        }
        reinterpret_cast<Runtime::Upload>(game+Runtime::frame_rva)(cloth+0x200,nullptr,upload.data());
        if(replace_during_kick)
        {
            require(!Runtime::hold_local_time(),"new allocation does not inherit held output state");
            require(!std::memcmp(upload.data(),cloth+0x200,788),"replacement allocation receives native frame including reboot");
            return;
        }
        if(expect_hold)
        {
            std::uint32_t reboot=1;std::memcpy(&reboot,upload.data()+760,4);require(reboot==0,"output-only reboot suppressed");
            for(unsigned i=0;i<788;++i)if(!(i>=192&&i<256)&&!(i>=760&&i<764))
                require(upload[i]==cloth[0x200+i],"unowned frame fields exact");
            std::array<std::byte,788> foreign{};foreign.fill(std::byte{0x57});
            reinterpret_cast<Runtime::Upload>(game+Runtime::frame_rva)(foreign.data(),nullptr,upload.data());
            require(upload==foreign,"foreign frame copy stays exact inside owned callback");
        }
        else
        {require(cloth[0x550]==std::byte{1},"unlock resets at owning native callback");cloth[0x550]=std::byte{0};}
    }
    static void *evaluate(void *result,void *processing)
    {
        ++observed;std::uintptr_t input=0;std::memcpy(&input,static_cast<std::byte *>(processing)+0x50,8);
        require(input>=0x10000,"valid hierarchy input");
        require(TryAcquireSRWLockExclusive(&runtime.gate_)!=0,"no accessory gate held across native hierarchy");
        ReleaseSRWLockExclusive(&runtime.gate_);return result;
    }
    static void setup()
    {
        game=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x4000000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
        require(game!=0,"private image allocation");
        for(const auto &hook:native_cloth_hooks)std::memcpy(reinterpret_cast<void *>(game+hook.rva),hook.bytes.data(),64);
        std::memcpy(reinterpret_cast<void *>(game+native_accessory_frame_hook.rva),native_accessory_frame_hook.bytes.data(),64);
        for(auto after:std::array<std::uintptr_t,4>{0x1D3B786,0x1F3EF39,0x1F3F286,0x1E5AC0D})
        {
            auto *code=reinterpret_cast<std::byte *>(game+after-9);
            const unsigned char prefix[]{0x48,0x83,0xEC,0x28,0xE8},suffix[]{0x48,0x83,0xC4,0x28,0xC3};
            std::memcpy(code,prefix,5);const auto displacement=static_cast<std::int32_t>(0x1897030-after);
            std::memcpy(code+5,&displacement,4);std::memcpy(code+9,suffix,5);
        }
        FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(game),0x4000000);
        require(stepper.install(game,0x4000000)&&runtime.install(game,0x4000000),"six real MinHook entries installed from exact game bytes");
        runtime.frame_=&copy;cloth_pose::StepperTestAccess::connect(stepper,runtime,&kick);
        *reinterpret_cast<std::uint8_t *>(game+0x3719E61)=1;
        *reinterpret_cast<std::uint8_t *>(game+0x3EC258C)=1;
        const auto clock_address=ptr(clocks);
        std::memcpy(reinterpret_cast<void *>(game+0x37E0250),&clock_address,8);std::memcpy(reinterpret_cast<void *>(game+0x3FE1088),&clock_address,8);
        put(clocks,0,game+0x28FB968);for(unsigned i=0;i<3;++i)put(clocks,0xA0+i*0x70,std::int16_t{1});
        put(parent,0xBC,std::uint32_t{7});put(parent,0x1A8,ptr(parent_data));put(indirect,8,ptr(parent));
        runtime.owner_={ptr(parent),ptr(parent_data),ptr(parent_hierarchy),7};runtime.available_=true;
        runtime.root_.store(ptr(parent_data)+0x1C0);runtime.inventory_.mask=7;
        const auto object=frame_storage(identity);put(parent_data,0x1C0,object);
        put(parent_context,0x10,ptr(parent_data)+0x1C0);put(parent_processing,8,ptr(parent_context));
        put(parent_processing,0x28,ptr(parent_hierarchy));parent_segment[8]=205;
        put(parent_processing,0x38,ptr(parent_segment));put(parent_processing,0x58,ptr(solved));
        for(auto &joint:solved){joint[0]=joint[5]=joint[10]=joint[12]=joint[13]=joint[14]=1;}
        solved[45][7]=1.6f;solved[30][7]=1.3f;
        runtime.observe(ptr(parent_processing));require(runtime.parent_valid_,"head/chest read from exact native base output");
        require(!runtime.thumbnail_subject().valid,"no thumbnail subject scan without a request");
        runtime.request_thumbnail_subject();runtime.observe(ptr(parent_processing));
        const auto thumbnail=runtime.thumbnail_subject();
        require(thumbnail.valid&&thumbnail.points[45].y==1.6f&&thumbnail.points[30].y==1.3f,
            "thumbnail copies owned head/chest and complete base coordinates after evaluation");
        solved[45][7]=1.7f;runtime.observe(ptr(parent_processing));
        require(runtime.thumbnail_subject().points[45].y==1.6f,"thumbnail sample is immutable without another request");
        solved[45][7]=1.6f;
        for(unsigned index=0;index<3;++index)
        {
            auto &c=children[index];const auto &rig=cloth_pose::mapping::rigs[index];
            put(c.process,0,game+0x2BAF780);put(c.process,0xBC,index+10);put(c.process,0x1A8,ptr(c.data));
            put(c.data,0x20,ptr(c.hierarchy));put(c.process,0x238,ptr(c.composite));put(c.composite,8,ptr(c.process));
            put(c.composite,0x140,std::uint32_t{1});put(c.composite,0x148,ptr(c.cloth));
            put(c.process,0x4E0,ptr(indirect));put(c.process,0x4E8,std::uint32_t{7});put(c.cloth,0x540,ptr(c.process));
            put(c.cloth,0x689,std::uint8_t{1});put(c.cloth,0x1F8,ptr(c.hierarchy));
            for(unsigned buffer=0;buffer<3;++buffer)
            {
                const unsigned offset=buffer==0?0x750:buffer==1?0x758:0x780;
                put(c.cloth,offset,ptr(c.wrappers[buffer]));put(c.wrappers[buffer],0,std::uintptr_t{0x100000+index*16+buffer});
                put(c.wrappers[buffer],0x18,std::uintptr_t{0x800000+index*16+buffer});
            }
            put(c.cloth,0x200+192,object);put(c.cloth,0x200+760,std::uint32_t{1});
            put(c.data,0x1C0,object);put(c.data,0x240,std::uintptr_t{0x12345678});put(c.data,0x248,std::uintptr_t{0x87654321});
            put(c.context,0x10,ptr(c.data)+0x1C0);put(c.processing,8,ptr(c.context));put(c.processing,0x28,ptr(c.hierarchy));
            c.segment[8]=rig.count;put(c.processing,0x38,ptr(c.segment));put(c.processing,0x50,ptr(c.inputs));
            for(auto &joint:c.inputs)joint.values[0]=joint.values[1]=joint.values[2]=joint.values[7]=1;
            runtime.inventory_.children[index]={ptr(c.process),ptr(c.data),ptr(c.cloth),ptr(c.hierarchy),index+10};
        }
    }
    static void run()
    {
        setup();require(runtime.request(true,true)&&runtime.request(false,true),"independent requests accepted");
        // Captured from the failing B1BB session: hair joint 9 and necklace
        // joint 29 had 0xFFFFFFFF in scale W, an unused native scratch lane.
        const std::uint32_t opaque=0xFFFFFFFF;
        std::memcpy(&children[0].inputs[9].values[3],&opaque,4);
        std::memcpy(&children[2].inputs[29].values[3],&opaque,4);
        const auto original_clocks=clocks;
        for(unsigned index=0;index<3;++index)
        {
            auto &c=children[index];const auto original_inputs=c.inputs;const auto original_cloth=c.cloth;
            runtime.hierarchy(nullptr,c.processing.data(),&evaluate);
            require(runtime.states_[index].status==Runtime::Status::locked,"complete owned hierarchy captures shape");
            require(!std::memcmp(c.inputs.data(),original_inputs.data(),sizeof(c.inputs)),"caller inputs preserved");
            cloth_pose::StepperTestAccess::kick(c.cloth.data());
            require(c.cloth==original_cloth,"held callback never mutates native frame or reboot state");
        }
        require(runtime.view(true).requested&&runtime.view(false).requested,"both groups independently held");
        const auto fixed_shapes=std::array{runtime.states_[0].shape,runtime.states_[1].shape,runtime.states_[2].shape};
        // Move the complete actor, then bend head/chest independently. Child
        // roots may be refreshed a frame later than the parent during a move.
        for(unsigned move=0;move<120;++move)
        {
            auto object=identity;object.values[3]=-277+move*.013;object.values[7]=22;object.values[11]=598;
            put(parent_data,0x1C0,frame_storage(object));
            solved[45][3]=float(move)*.002f;solved[30][3]=-float(move)*.001f;
            runtime.observe(ptr(parent_processing));
            for(unsigned index=0;index<3;++index)
            {
                if(move%2==0)put(children[index].data,0x1C0,frame_storage(object));
                runtime.hierarchy(nullptr,children[index].processing.data(),&evaluate);
                if(runtime.states_[index].status!=Runtime::Status::locked)
                    std::fprintf(stderr,"Movement failure: move=%u rig=%u status=%u parent_valid=%u\n",move,index,unsigned(runtime.states_[index].status),runtime.parent_valid_);
                require(runtime.states_[index].status==Runtime::Status::locked,"moving parent and delayed child root retain physics lock");
                require(!std::memcmp(&fixed_shapes[index],&runtime.states_[index].shape,offsetof(Shape,follower_count)+sizeof(unsigned)),"movement never recaptures locked baseline");
                cloth_pose::StepperTestAccess::kick(children[index].cloth.data());
                Affine held;require(frame_affine(runtime.states_[index].frame,held),"held output frame stays valid after movement");
                const auto rendered=cloth_pose::multiply(runtime.states_[index].frame_object,held);
                const auto expected=cloth_pose::multiply(cloth_pose::multiply(cloth_pose::multiply(
                    runtime.states_[index].frame_anchor,fixed_shapes[index].inverse_anchor),fixed_shapes[index].captured_object),fixed_shapes[index].cloth_to_model);
                for(unsigned k=0;k<12;++k)require(std::abs(rendered.values[k]-expected.values[k])<.0001,"GPU output follows current anchor with translation applied once");
            }
        }
        const auto baseline=runtime.states_[2].shape;
        // Whole-character placement can publish its root after the base
        // hierarchy observer and before an accessory hierarchy consumes it.
        // The retained model-space joint is still valid, but its old world
        // anchor must not leave the locked accessory at the previous location.
        for(unsigned move=0;move<120;++move)
        {
            runtime.observe(ptr(parent_processing));
            const auto old_object=runtime.object_;
            const auto old_anchors=runtime.anchors_;
            Offset movement;movement.translation={float(move)*.01f,2,-3};
            movement.rotation={32.1f,115.2f+float(move),.5f};
            Affine moved;require(offset_matrix(movement,moved),"late actor root is a valid rigid transform");
            put(parent_data,0x1C0,frame_storage(moved));
            for(unsigned index=0;index<3;++index)
            {
                Affine local;
                require(cloth_pose::relative_affine(old_object,old_anchors[index==2],local),"recover observed model anchor");
                const auto expected=cloth_pose::multiply(moved,local);
                runtime.hierarchy(nullptr,children[index].processing.data(),&evaluate);
                require(runtime.states_[index].status==Runtime::Status::locked,"late actor transform retains lock");
                for(unsigned k=0;k<12;++k)
                    require(std::abs(runtime.states_[index].frame_anchor.values[k]-expected.values[k])<.0001,
                        "accessory uses current actor root even before the next base observation");
                cloth_pose::StepperTestAccess::kick(children[index].cloth.data());
            }
        }
        for(unsigned n=0;n<120;++n)
        {
            Offset offset;offset.translation={float(n)*.001f,0,0};offset.rotation={0,float(n),0};
            require(runtime.set_offset(false,offset),"necklace placement accepted");
            runtime.hierarchy(nullptr,children[2].processing.data(),&evaluate);cloth_pose::StepperTestAccess::kick(children[2].cloth.data());
            require(!std::memcmp(&baseline,&runtime.states_[2].shape,sizeof(baseline)),"repeated placement never recaptures baseline");
            require(runtime.view(true).offset==Offset{},"necklace placement leaves hair unchanged");
        }
        runtime.set_offset(false,{});runtime.request(false,false);
        require(runtime.view(false).status==Runtime::Status::releasing,"unlock awaits native inputs");
        require(!runtime.invoke_kick(children[2].cloth.data(),&kick),"unlock does not reset against stale pose matrices");
        runtime.hierarchy(nullptr,children[2].processing.data(),&evaluate);expect_hold=false;
        require(runtime.invoke_kick(children[2].cloth.data(),&kick),"unlock native reset executed");expect_hold=true;
        require(runtime.view(false).status==Runtime::Status::unlocked&&runtime.view(true).requested,"unlock necklace keeps hair locked");
        require(clocks==original_clocks,"all global clock bytes exact");
        // The GPU allocation identity includes both wrapper and underlying
        // resource/offset. Reusing a wrapper must invalidate the captured shape.
        put(children[0].wrappers[0],0x18,std::uintptr_t{0x900000});
        require(!runtime.invoke_kick(children[0].cloth.data(),&kick)&&runtime.states_[0].status==Runtime::Status::changed,"allocation reuse invalidates lock");
        require(runtime.request(false,true),"necklace can lock again after release");
        runtime.hierarchy(nullptr,children[2].processing.data(),&evaluate);
        replace_during_kick=true;runtime.invoke_kick(children[2].cloth.data(),&kick);replace_during_kick=false;
        require(runtime.states_[2].status==Runtime::Status::changed,"allocation change inside native kick also invalidates lock");
        // A concurrent release must finish after the already-running callback,
        // without holding a gate that a native reentrant call would need.
        entered=CreateEventW(nullptr,TRUE,FALSE,nullptr);unblock=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        HANDLE finished=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        std::thread callback([]{runtime.invoke_kick(children[1].cloth.data(),&kick);});
        require(WaitForSingleObject(entered,5000)==WAIT_OBJECT_0,"callback entered");
        std::thread release([&]{runtime.release();SetEvent(finished);});
        require(WaitForSingleObject(finished,30)==WAIT_TIMEOUT,"release waits for native callback");
        SetEvent(unblock);callback.join();release.join();CloseHandle(entered);entered=nullptr;
        require(!Runtime::hold_local_time()&&!runtime.view(true).requested,"release clears selection and local scope");
        CloseHandle(unblock);CloseHandle(finished);
        MH_DisableHook(MH_ALL_HOOKS);MH_Uninitialize();Runtime::instance_=nullptr;
        VirtualFree(reinterpret_cast<void *>(game),0,MEM_RELEASE);
        std::puts("Native accessory locks: exact six-hook install, three rigs, private frame copy, 120 edits, independent release, nested foreign callbacks, resource invalidation and callback barrier passed.");
    }
};
}
int main(){accessory::TestAccess::run();}
