#include "../src/eye_gaze.hpp"
#include "eye_gaze_native_bind.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <thread>

using namespace eye_gaze;
static std::atomic<unsigned> checks{0};
static void require(bool value, const char *message)
{
    ++checks;
    if (!value) { std::fprintf(stderr,"FAIL: %s\n",message); std::exit(1); }
}
static bool close(float a, float b, float tolerance = 0.0001f) { return std::abs(a-b) < tolerance; }
using Joints = std::array<body_pose::JointParams,base_joint_count>;
static Joints simple_joints()
{
    Joints joints{};
    for (auto &joint : joints) { joint.values[0]=joint.values[1]=joint.values[2]=joint.values[7]=1; }
    // Head-local forward is-Y, neutral eye rotation is+90degX.
    for (auto eye : eye_inputs) { joints[eye].values[4]=joints[eye].values[7]=0.70710678118f; }
    joints[45].values[8] = -0.0316f;
    joints[46].values[8] = 0.0316f;
    return joints;
}
static Vec3 eye_direction(const Joints &joints,std::size_t eye)
{
    Matrix m{};
    require(local_matrix(joints[eye],m),"valid eye matrix");
    return {m.values[8],m.values[9],m.values[10]};
}
static void pure_math()
{
    auto native_bind=eye_gaze_fixture::native_bind();
    Matrix native_head{};
    require(head_matrix(native_bind,identity(),native_head),"original PAK head chain matrices valid");
    for (std::size_t index=0;index<eye_inputs.size();++index)
    {
        const auto eye=eye_inputs[index];
        Matrix local{};
        require(local_matrix(native_bind[eye],local),"original PAK eye local matrix valid");
        const auto world=multiply(native_head,local);
        const auto expected=eye_gaze_fixture::eye_world[index];
        require(close(world.values[12],expected.x,0.000002f) && close(world.values[13],expected.y,0.000002f) &&
                close(world.values[14],expected.z,0.000002f),"original PAK full FK matches independently exported world bind eyes");
        require(close(world.values[8],0,0.00001f) && close(world.values[9],0,0.00001f) && close(world.values[10],1,0.00001f),
                "original eye neutral forward is local+Z and native world+Z");
    }
    const auto native_camera=transform_point(native_head,{0,-2,0.065f});
    require(look_at(native_bind,identity(),native_camera)==Status::applied,"actual original bind rig accepts camera gaze");
    const auto baseline = simple_joints();
    for (float x : {-0.3f,0.0f,0.3f}) for (float z : {-0.2f,0.0f,0.2f})
    {
        auto joints = baseline;
        const Vec3 target{x,-2,z};
        require(look_at(joints,identity(),target)==Status::applied,"front cone applies without clamp");
        for (auto eye : eye_inputs)
        {
            Vec3 desired{target.x-joints[eye].values[8],target.y,target.z};
            const float length = std::sqrt(desired.x*desired.x+desired.y*desired.y+desired.z*desired.z);
            const auto direction = eye_direction(joints,eye);
            require(close(direction.x,desired.x/length) && close(direction.y,desired.y/length) && close(direction.z,desired.z/length),
                    "both eyes converge independently on the same camera point");
        }
        for (std::size_t input=0;input<joints.size();++input)
            for (std::size_t component=0;component<12;++component)
                if (!((input==45 || input==46) && component>=4 && component<8))
                    require(joints[input].values[component]==baseline[input].values[component],"body/face/lids/translations/scales untouched");
    }
    const Targets split{{.45f,-2,.25f},{-.35f,-3,-.2f}};
    auto split_joints=baseline;
    require(look_at_targets(split_joints,identity(),split)==Status::applied,"independent eye targets apply");
    for(auto eye:eye_inputs)
    {
        const auto target=eye==45?split.right:split.left;
        const Vec3 delta{target.x-baseline[eye].values[8],target.y,target.z};
        const float norm=std::sqrt(delta.x*delta.x+delta.y*delta.y+delta.z*delta.z);
        const auto ray=eye_direction(split_joints,eye);
        require(close(ray.x,delta.x/norm)&&close(ray.y,delta.y/norm)&&close(ray.z,delta.z/norm),"native 45 is right and 46 is left");
    }
    auto invalid_split=baseline;
    require(look_at_targets(invalid_split,identity(),{split.left,{0,2,0}})==Status::behind_head,"one behind-head target rejects pair");
    require(!std::memcmp(invalid_split.data(),baseline.data(),sizeof(baseline)),"invalid second eye cannot partially apply first eye");
    for (float x : {-100.0f,100.0f}) for (float z : {-100.0f,100.0f})
    {
        auto joints=baseline;
        require(look_at(joints,identity(),{x,-0.1f,z})==Status::clamped,"extreme front targets clamp");
        for (auto eye : eye_inputs)
        {
            const auto head=eye_direction(joints,eye);
            const Vec3 neutral{head.x,head.z,-head.y};
            require(std::abs(std::atan2(neutral.x,neutral.z))<=max_yaw+0.0001f,"yaw bounded");
            require(std::abs(std::atan2(neutral.y,std::hypot(neutral.x,neutral.z)))<=max_pitch+0.0001f,"pitch bounded");
            require(neutral.z>0.7f,"no eye rollover");
        }
    }
    for (Vec3 target : {Vec3{0,2,0},Vec3{0,0,0},Vec3{NAN,0,0}})
    {
        auto joints=baseline;
        const auto status=look_at(joints,identity(),target);
        require(status!=Status::applied && status!=Status::clamped,"behind/coincident/nonfinite target rejected");
        require(!std::memcmp(joints.data(),baseline.data(),sizeof(joints)),"rejected math is transactional");
    }
    auto joints=baseline;
    joints[25].values[5]=std::sin(0.6f); joints[25].values[7]=std::cos(0.6f);
    joints[26].values[4]=std::sin(-0.3f); joints[26].values[7]=std::cos(-0.3f);
    joints[42].values[6]=std::sin(0.2f); joints[42].values[7]=std::cos(0.2f);
    joints[0].values[8]=0.2f; joints[25].values[9]=1.3f;
    Matrix root=identity(); root.values[12]=-1145.449f; root.values[13]=-71.456f; root.values[14]=-530.205f;
    Matrix head{};
    require(head_matrix(joints,root,head),"posed full head chain");
    const Vec3 world=transform_point(head,{0.1f,-2,0.15f});
    require(look_at(joints,root,world)==Status::applied,"camera transforms through posed body and distant world origin");
    const auto ray=eye_direction(joints,45);
    const float norm=std::sqrt(0.1316f*0.1316f+4+0.15f*0.15f);
    require(close(ray.x,0.1316f/norm,0.0002f) && close(ray.y,-2/norm,0.0002f) && close(ray.z,0.15f/norm,0.0002f),
            "world/local convention matches posed camera ray");
    joints=baseline;
    auto invalid=identity(); invalid.values[0]=0;
    require(look_at(joints,invalid,{0,-2,0})==Status::invalid_input,"singular root rejected");
    joints[42].values[7]=0;
    require(look_at(joints,identity(),{0,-2,0})==Status::invalid_input,"invalid head quaternion rejected");
}

using WorkJoints=std::array<body_pose::JointParams,base_named_joint_count>;
static WorkJoints native_input{}, rendered_input{};
static std::uintptr_t expected_result=0, expected_processing=0;
static unsigned native_calls=0;
static unsigned observer_calls=0;
static bool expect_scratch=false;
static unsigned middleware_calls=0;
static bool middleware_edit=false,middleware_active=false;
static bool middleware_eye_edit=false;
static Quat authored_eye{0.60876143f,0,0,0.79335334f};
static void *original_evaluate(void *result,void *processing)
{
    ++native_calls;
    require(reinterpret_cast<std::uintptr_t>(result)==expected_result && reinterpret_cast<std::uintptr_t>(processing)==expected_processing,
            "typed ABI/result and processing arguments survive native relocation");
    const auto *input=*reinterpret_cast<const body_pose::JointParams **>(static_cast<std::uint8_t *>(processing)+0x50);
    require((input!=native_input.data())==(expect_scratch || middleware_edit || middleware_eye_edit),"only gated native target uses private input copy");
    // The real hierarchy VM writes all generated named records after the89
    // direct inputs. The old89-record gaze scratch corrupts its caller here.
    auto *writable=const_cast<body_pose::JointParams *>(input);
    for (std::size_t joint=base_joint_count;joint<base_named_joint_count;++joint)
        for (std::size_t component=0;component<12;++component)
            writable[joint].values[component]=float(native_calls+joint+component);
    std::memcpy(rendered_input.data(),input,sizeof(rendered_input));
    *static_cast<std::uint32_t *>(result)=0x13572468;
    return result;
}
static void observe_hierarchy(void *result,void *processing)
{
    ++observer_calls;
    require(!middleware_active && middleware_calls==native_calls,"observer occurs after middleware returns, once per native call");
    require(observer_calls==native_calls,"observer occurs once after each original hierarchy call on every path");
    require(*static_cast<std::uint32_t *>(result)==0x13572468,"observer sees native completion result");
    const auto *input=*reinterpret_cast<const body_pose::JointParams **>(static_cast<std::uint8_t *>(processing)+0x50);
    require(input==native_input.data(),"shared cloth observer sees restored input pointer, never gaze scratch");
    require(input[204].values[11]==float(native_calls+204+11),"native generated tail survives scratch restoration before observer");
}
static void *hierarchy_middleware(void *result,void *processing,Runtime::Evaluator original)
{
    ++middleware_calls;
    const auto before=native_calls;
    require(!middleware_active,"middleware dispatch does not recurse into itself");
    middleware_active=true;
    void *returned=nullptr;
    if (middleware_edit || middleware_eye_edit)
    {
        auto **field=reinterpret_cast<const body_pose::JointParams **>(static_cast<std::uint8_t *>(processing)+0x50);
        const auto *parent_input=*field;
        alignas(16) WorkJoints scratch{};
        std::memcpy(scratch.data(),parent_input,sizeof(scratch));
        if (middleware_edit) scratch[0].values[8]+=7.0f;
        if (middleware_eye_edit)
            for (auto eye : eye_inputs) std::memcpy(scratch[eye].values+4,&authored_eye,sizeof(Quat));
        *field=scratch.data();
        returned=original(result,processing);
        require(*field==scratch.data(),"native original retains middleware input pointer");
        std::memcpy(const_cast<body_pose::JointParams *>(parent_input)+base_joint_count,
                    scratch.data()+base_joint_count,(base_named_joint_count-base_joint_count)*sizeof(body_pose::JointParams));
        *field=parent_input;
    }
    else returned=original(result,processing);
    require(native_calls==before+1,"middleware invokes native evaluator exactly once");
    middleware_active=false;
    return returned;
}
template<class T> static void put(std::uint8_t *buffer,std::size_t offset,const T &value)
{ std::memcpy(buffer+offset,&value,sizeof(value)); }

int main()
{
    pure_math();
    constexpr std::size_t image_size=0x3FE2000, target_rva=0x217B630;
    auto *image=static_cast<std::uint8_t *>(VirtualAlloc(nullptr,image_size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    require(image!=nullptr,"isolated native fixture image");
    const auto base=reinterpret_cast<std::uintptr_t>(image);
    auto *target=image+target_rva;
    const std::uint8_t native_code[]{
        0x4C,0x8B,0xDC,0x41,0x54,0x41,0x55,0x41,0x56,0x48,0x81,0xEC,0x90,0,0,0,
        0x48,0x81,0xC4,0x90,0,0,0,0x41,0x5E,0x41,0x5D,0x41,0x5C,
        0x48,0xB8,0,0,0,0,0,0,0,0,0xFF,0xE0};
    std::memcpy(target,native_code,sizeof(native_code));
    const auto destination=reinterpret_cast<std::uintptr_t>(&original_evaluate);
    put(target,sizeof(native_code)-10,destination);
    Runtime invalid;
    require(!invalid.install(base,image_size),"non-executable native memory rejected");
    DWORD protection=0;
    require(VirtualProtect(target,sizeof(native_code),PAGE_EXECUTE_READWRITE,&protection)!=0,"fixture executable page");
    target[9]^=1;
    Runtime bad_signature;
    require(!bad_signature.install(base,image_size),"wrong native signature rejected");
    target[9]^=1;
    Runtime truncated;
    require(!truncated.install(base,target_rva+15),"short executable image rejected");
    Runtime overflow;
    require(!overflow.install(std::numeric_limits<std::uintptr_t>::max()-4,image_size),"overflow rejected");
    require(FlushInstructionCache(GetCurrentProcess(),target,sizeof(native_code))!=0,"flush native fixture instructions");
    Runtime runtime;
    require(runtime.install(base,image_size,&observe_hierarchy,&hierarchy_middleware),runtime.error());
    require(runtime.install(base,image_size,&observe_hierarchy,&hierarchy_middleware),"same install idempotent");
    require(!runtime.install(base,image_size,nullptr),"shared observer cannot be replaced after hook install");
    require(!runtime.install(base,image_size,&observe_hierarchy),"shared middleware cannot be replaced after hook install");
    Runtime duplicate;
    require(!duplicate.install(base,image_size),"second hook owner rejected");
    auto invoke=reinterpret_cast<void *(*)(void *,void *)>(target);

    alignas(16) std::array<std::uint8_t,0x300> data{};
    alignas(16) std::array<std::uint8_t,0x100> skeleton{},hierarchy{},processing{};
    alignas(16) std::array<std::uint8_t,0x30> context{};
    const auto data_address=reinterpret_cast<std::uintptr_t>(data.data());
    const auto skeleton_address=reinterpret_cast<std::uintptr_t>(skeleton.data());
    const auto hierarchy_address=reinterpret_cast<std::uintptr_t>(hierarchy.data());
    put(data.data(),0x1C0,identity());
    put(hierarchy.data(),0x2C,std::uint32_t{64});
    hierarchy[64+0x10]=205; hierarchy[64+0x12]=89;
    put(skeleton.data(),0x40,hierarchy_address);
    put(context.data(),0,skeleton_address); put(context.data(),0x10,data_address+0x1C0);
    // +18/+30 are unrelated native workbuffer fields, deliberately poisoned
    // to catch the incorrect assumption that they hold the object transform.
    put(context.data(),0x18,std::uintptr_t{0xBAD0BAD0});
    put(processing.data(),0x08,reinterpret_cast<std::uintptr_t>(context.data()));
    put(processing.data(),0x28,hierarchy_address); put(processing.data(),0x30,std::uintptr_t{0xBAD0BAD0});
    put(processing.data(),0x38,hierarchy_address+64);
    const auto direct_inputs=simple_joints();
    std::copy(direct_inputs.begin(),direct_inputs.end(),native_input.begin());
    const auto native_pointer=native_input.data();
    put(processing.data(),0x50,native_pointer);
    std::uint32_t result=0;
    expected_result=reinterpret_cast<std::uintptr_t>(&result);
    expected_processing=reinterpret_cast<std::uintptr_t>(processing.data());
    const auto clock_address=base+0x3800000;
    put(image,0x37E0250,clock_address); put(image,0x3FE1088,clock_address);
    put(image,0x3800000,base+0x28FB968); image[0x3EC258C]=1;
    for (std::size_t i=0;i<3;++i) put(image,0x3800000+i*0x70+0xA0,std::int16_t{2});
    OwnerIdentity owner{data_address,skeleton_address,hierarchy_address,123,456,789};
    runtime.synchronize(true,owner,nullptr);
    runtime.publish_camera({0.15f,-2,0.1f});
    const auto start_epoch=runtime.snapshot().epoch;
    require(runtime.request(true,start_epoch),"UI enabled intent accepted with current epoch");
    runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().enabled,"native Photo update accepts intent");
    const WorkJoints original=native_input;
    auto consume=[&]
    {
        const auto returned=invoke(&result,processing.data());
        require(returned==&result && result==0x13572468,"native result and return pass through");
        require(*reinterpret_cast<const body_pose::JointParams **>(processing.data()+0x50)==native_pointer,"exact original pointer restored before later native exports");
        require(!std::memcmp(native_input.data(),original.data(),sizeof(Joints)),"direct animation inputs stay native; generated tail belongs to native evaluator");
        return std::uint32_t{77};
    };
    expect_scratch=false;
    require(consume()==77,"unbracketed hierarchy call remains original");
    require(runtime.invoke_consumer(context.data(),2,consume)==77,"foreign segment remains original");
    auto foreign_context=context; put(foreign_context.data(),0,skeleton_address+8);
    require(runtime.invoke_consumer(foreign_context.data(),0,consume)==77,"foreign skeleton remains original");
    expect_scratch=true;
    const auto before=native_calls;
    require(runtime.invoke_consumer(context.data(),0,consume)==77,"complete native consumer return preserved");
    require(native_calls==before+1 && runtime.snapshot().applied==1 && runtime.snapshot().captured,"native evaluator once; capture/application recorded");
    require(std::memcmp(rendered_input[45].values+4,original[45].values+4,sizeof(Quat))!=0,"rendered eyes changed");
    for (std::size_t j=0;j<base_joint_count;++j)
        if (j!=45 && j!=46) require(!std::memcmp(&rendered_input[j],&original[j],sizeof(body_pose::JointParams)),"all other render inputs exact");
    const Targets separate{{.45f,-2,.25f},{-.35f,-3,-.2f}};
    auto expected_eyes=direct_inputs;
    require(look_at_targets(expected_eyes,identity(),separate)==Status::applied,"separate runtime reference");
    runtime.publish_targets(separate);
    runtime.invoke_consumer(context.data(),0,consume);
    for(auto eye:eye_inputs)
        require(!std::memcmp(&rendered_input[eye],&expected_eyes[eye],sizeof(body_pose::JointParams)),"native hook routes each anatomical eye to selected target");
    runtime.publish_camera({0.15f,-2,0.1f});
    runtime.request_reset(); runtime.synchronize(true,owner,nullptr);
    expect_scratch=false;
    runtime.invoke_consumer(context.data(),0,consume);
    require(!runtime.snapshot().enabled && !std::memcmp(rendered_input.data(),original.data(),sizeof(Joints)),"reset restores original gaze without changing body input");

    require(runtime.request(true,runtime.snapshot().epoch),"enable again"); runtime.synchronize(true,owner,nullptr);
    expect_scratch=true;
    runtime.invoke_consumer(context.data(),0,consume);
    // Change just native expression eye rotation; following calls must preserve
    // that new baseline on reset, not replay the former expression's eyes.
    native_input[45].values[4]=0.5f; native_input[45].values[7]=0.8660254038f;
    const auto expression_input=native_input;
    auto expression_consume=[&]
    {
        invoke(&result,processing.data());
        require(!std::memcmp(native_input.data(),expression_input.data(),sizeof(Joints)),"new expression stays native");
        return std::uint32_t{11};
    };
    runtime.invoke_consumer(context.data(),0,expression_consume);
    require(runtime.snapshot().rebased==1,"native expression gaze captured independently");
    runtime.request_reset(); runtime.synchronize(true,owner,nullptr); expect_scratch=false;
    runtime.invoke_consumer(context.data(),0,expression_consume);
    require(!std::memcmp(rendered_input.data(),expression_input.data(),sizeof(Joints)),"reset returns new native expression eyes");

    require(runtime.request(true,runtime.snapshot().epoch),"enable for thaw race"); runtime.synchronize(true,owner,nullptr);
    const auto old_epoch=runtime.snapshot().epoch;
    put(image,0x3800000+0x80,0.016f);
    runtime.invoke_consumer(context.data(),0,expression_consume);
    require(!runtime.snapshot().enabled && runtime.snapshot().epoch!=old_epoch,"unexpected native thaw invalidates enabled state before application");
    put(image,0x3800000+0x80,0.0f); runtime.synchronize(true,owner,nullptr);
    require(!runtime.request(true,old_epoch),"stale UI cannot reactivate after thaw");
    require(runtime.request(true,runtime.snapshot().epoch),"fresh request after native re-pause"); runtime.synchronize(true,owner,nullptr);
    expect_scratch=true;
    std::atomic<bool> output_started{false},finish_output{false};
    auto worker=std::async(std::launch::async,[&]
    {
        return runtime.invoke_consumer(context.data(),0,[&]
        {
            expression_consume();
            output_started.store(true);
            while (!finish_output.load()) SwitchToThread();
            return std::uint32_t{31};
        });
    });
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while (!output_started.load() && std::chrono::steady_clock::now()<deadline) SwitchToThread();
    require(output_started.load(),"consumer reached later world/skinning output");
    auto release=std::async(std::launch::async,[&] { runtime.release(); });
    require(release.wait_for(std::chrono::milliseconds(30))==std::future_status::timeout,"Space/exit release waits entire consumer, not just hierarchy hook");
    finish_output.store(true);
    require(worker.get()==31,"later native output completes unchanged"); release.get();
    require(!runtime.snapshot().enabled && !runtime.snapshot().frozen && !runtime.snapshot().captured,"release clears session intent/capture");
    expect_scratch=false;
    runtime.invoke_consumer(context.data(),0,expression_consume);
    require(!std::memcmp(rendered_input.data(),expression_input.data(),sizeof(Joints)),"queued released consumer uses native original eyes");
    runtime.synchronize(true,owner,nullptr);
    require(runtime.request(true,runtime.snapshot().epoch),"new session explicit request");
    auto replacement=owner; ++replacement.player_generation;
    runtime.synchronize(true,replacement,nullptr);
    require(!runtime.snapshot().enabled,"owner generation change rejects queued old request");

    middleware_edit=true;
    expect_scratch=false;
    expression_consume();
    require(close(rendered_input[0].values[8],native_input[0].values[8]+7),"attachment middleware works independently of gaze or body selection");
    require(!std::memcmp(rendered_input[45].values+4,native_input[45].values+4,sizeof(Quat)),"attachment-only middleware preserves original eyes");
    require(runtime.request(true,runtime.snapshot().epoch),"enable gaze while middleware installed");
    runtime.synchronize(true,replacement,nullptr);
    expect_scratch=true;
    runtime.invoke_consumer(context.data(),0,expression_consume);
    require(close(rendered_input[0].values[8],native_input[0].values[8]+7),"middleware receives and preserves the gaze scratch inputs");
    require(std::memcmp(rendered_input[45].values+4,native_input[45].values+4,sizeof(Quat))!=0,"composed middleware retains camera gaze");
    require(*reinterpret_cast<const body_pose::JointParams **>(processing.data()+0x50)==native_pointer,"nested middleware/gaze scratch pointers both restored before observer and caller");
    // An actual whole-expression eye payload arrives before gaze. Explicit
    // look-at must win, then its reset reveals the current authored expression.
    middleware_eye_edit=true;
    const auto rebases=runtime.snapshot().rebased;
    runtime.invoke_consumer(context.data(),0,expression_consume);
    require(runtime.snapshot().rebased==rebases+1,"gaze captures changed authored expression baseline");
    require(std::memcmp(rendered_input[45].values+4,&authored_eye,sizeof(Quat))!=0,"explicit camera gaze wins over authored expression eyes");
    require(close(rendered_input[0].values[8],native_input[0].values[8]+7),"simultaneous attachment transform survives full-face and gaze stages");
    runtime.request_reset(); runtime.synchronize(true,replacement,nullptr); expect_scratch=false;
    runtime.invoke_consumer(context.data(),0,expression_consume);
    for (auto eye : eye_inputs)
        require(!std::memcmp(rendered_input[eye].values+4,&authored_eye,sizeof(Quat)),"reset gaze reveals whole-expression eyes, not cutscene eyes");
    authored_eye={0.76604444f,0,0,0.64278764f};
    runtime.invoke_consumer(context.data(),0,expression_consume);
    require(!std::memcmp(rendered_input[45].values+4,&authored_eye,sizeof(Quat)),"switching preset while gaze disabled follows new authored eye pose");
    middleware_eye_edit=false;
    runtime.invoke_consumer(context.data(),0,expression_consume);
    for (auto eye : eye_inputs)
        require(!std::memcmp(rendered_input[eye].values+4,native_input[eye].values+4,sizeof(Quat)),"removing expression restores current native eyes without replaying captured pose");
    require(runtime.request(true,runtime.snapshot().epoch),"re-enable camera gaze after removing preset");
    runtime.synchronize(true,replacement,nullptr); expect_scratch=true;
    runtime.invoke_consumer(context.data(),0,expression_consume);
    require(std::memcmp(rendered_input[45].values+4,native_input[45].values+4,sizeof(Quat))!=0,"camera gaze still works after whole-expression removal");
    require(native_calls==observer_calls && native_calls==middleware_calls,"exactly one middleware/native/observer invocation on all paths");
    std::printf("Eye gaze: %u checks passed (native bind FK, convergence, bounds, private native input, prologue relocation, middleware/observer ordering, expression reset, epoch/owner invalidation and whole-consumer release).\n",checks.load());
}
