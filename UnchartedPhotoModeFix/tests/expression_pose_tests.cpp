#include "../src/expression_pose_runtime.hpp"
#include "../src/expression_pose_library.generated.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <thread>

using namespace expression_pose;
using Joint = body_pose::JointParams;
static std::atomic<unsigned> checks{0};
static void require(bool value, const char *message)
{
    ++checks;
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
template<class T> static void put(std::uint8_t *buffer, std::size_t offset, const T &value)
{ std::memcpy(buffer+offset, &value, sizeof(value)); }
alignas(16) static std::array<Joint, 430> posed{};
alignas(16) static std::array<std::uint8_t, 128> mask{};
alignas(16) static std::array<float, 28> controls{};
static body_pose::PoseDescriptor descriptor{mask.data(), posed.data(), controls.data(), layout::hierarchy_id, 0};
static body_pose::PoseView fixture_library[]{{"Fixture facial expression", &descriptor}};

static void data_checks()
{
    for (std::size_t index=0; index<posed.size(); ++index)
    {
        posed[index].values[0]=posed[index].values[1]=posed[index].values[2]=posed[index].values[7]=1;
        posed[index].values[8]=static_cast<float>(index)*0.0001f;
    }
    std::copy(std::begin(layout::allowed_face_mask), std::end(layout::allowed_face_mask), mask.begin());
    require(valid_library(fixture_library, 1), "reviewed facial ABI accepted");
    unsigned owned=0;
    for (std::uint32_t segment=0; segment<8; ++segment)
    {
        const auto &group=layout::segments[segment];
        std::array<Joint,205> workspace{};
        for (auto &joint : workspace) for (float &value : joint.values) value=-77;
        const auto before=workspace;
        const bool applied=apply_inputs({workspace.data(),group.named_count},segment,descriptor);
        require(applied==facial_segment(segment), "eyes and four actual facial segments are eligible");
        for (std::size_t local=0; local<group.named_count; ++local)
        {
            const bool allowed=owns(mask.data(),segment,local);
            owned+=allowed;
            const auto &expected=allowed ? posed[group.direct_start+local] : before[local];
            require(!std::memcmp(&workspace[local],&expected,sizeof(Joint)), "direct masks preserve all protected/generated inputs");
        }
        for (std::size_t local=group.named_count; local<workspace.size(); ++local)
            require(!std::memcmp(&workspace[local],&before[local],sizeof(Joint)), "workspace boundary preserved");
    }
    require(owned==296, "exact294 face deformers plus two original-archive eyeballs");
    require(!owns(mask.data(),7,0) && !owns(mask.data(),99,0), "empty/out-of-range groups never dereference block8");
    mask[0]=1; require(!valid_library(fixture_library,1), "body/eye ownership rejected"); mask[0]=0;
    mask[31]=1; require(!valid_library(fixture_library,1), "native float/pupil ownership rejected"); mask[31]=0;
    const auto saved=posed[128];
    posed[128].values[7]=0; require(!valid_library(fixture_library,1), "invalid face quaternion rejected"); posed[128]=saved;
    posed[128].values[0]=-1; require(!valid_library(fixture_library,1), "inverted face scale rejected"); posed[128]=saved;
    posed[128].values[8]=NAN; require(!valid_library(fixture_library,1), "nonfinite face translation rejected"); posed[128]=saved;
    descriptor.hierarchy_id^=1; require(!valid_library(fixture_library,1), "other native skeleton rejected"); descriptor.hierarchy_id^=1;
    require(!valid_library(nullptr,1) && !valid_library(fixture_library,0), "missing expression catalog rejected");
    std::array<Joint,88> truncated{};
    require(!apply_inputs(truncated,5,descriptor), "direct88 is insufficient for named107 workspace");
}

alignas(16) static std::array<Joint,205> native_inputs{}, rendered{};
alignas(16) static std::array<native_face::Solved,206> solved_outputs{};
static unsigned native_calls=0, downstream_calls=0;
static std::uint32_t current_segment=3;
static bool expect_scratch=false;
static Runtime::OwnerIdentity live_owner{};
static bool current_owner(const Runtime::OwnerIdentity &expected) { return expected==live_owner; }
static bool detailed_owner(const Runtime::OwnerIdentity &expected,OwnerFailure &failure)
{
    failure={};
    if(current_owner(expected))return true;
    failure={OwnerFailureCode::mismatch,4,0x10000,live_owner.player_generation,expected.player_generation};
    return false;
}
static std::array<std::uint32_t,14> native_commands(std::uint32_t segment,std::uintptr_t data,
                                                 std::uintptr_t cache=0x12340000,std::uintptr_t skin=0x23450000)
{
    const auto &group=layout::segments[segment];
    cache+=group.named_start*48;skin+=group.named_start*48;
    const auto lock=data+0x220;
    return {0x20010,0,0xA001A,0,static_cast<std::uint32_t>(cache),static_cast<std::uint32_t>(cache>>32),
        static_cast<std::uint32_t>(skin),static_cast<std::uint32_t>(skin>>32),
        static_cast<std::uint32_t>(lock),static_cast<std::uint32_t>(lock>>32),group.named_start,group.named_count,0x20005,0};
}
static void *native_evaluate(void *result, void *processing)
{
    ++native_calls;
    auto *input=*reinterpret_cast<Joint **>(static_cast<std::uint8_t *>(processing)+0x50);
    const auto &group=layout::segments[current_segment];
    require((input!=native_inputs.data())==expect_scratch, "only selected frozen face uses a private full workspace");
    std::copy_n(input,group.named_count,rendered.begin());
    for(std::size_t local=0;local<group.named_count;++local)
    {
        solved_outputs[local+1]={};
        solved_outputs[local+1].values[0]=input[local].values[8]+1;
    }
    for (std::size_t local=group.direct_count; local<group.named_count; ++local)
        for (float &value : input[local].values) value=static_cast<float>(local)+400;
    *static_cast<unsigned *>(result)=123;
    return result;
}
static void *downstream(void *result, void *processing, Runtime::Evaluator original)
{
    ++downstream_calls;
    return original(result,processing);
}

int main()
{
    require(valid_library(expression_pose::library::entries,std::size(expression_pose::library::entries)),
            "actual generated Genesis 9 product catalog passes runtime validation");
    require(std::size(expression_pose::library::entries)==109,
            "complete 109-entry release expression catalog");
    data_checks();
    constexpr std::size_t image_size=0x3FE2000;
    auto *image=static_cast<std::uint8_t *>(VirtualAlloc(nullptr,image_size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(image!=nullptr, "isolated fake image allocated");
    const auto base=reinterpret_cast<std::uintptr_t>(image);
    const auto clock=base+0x3800000;
    put(image,0x37E0250,clock); put(image,0x3FE1088,clock); put(image,0x3800000,base+0x28FB968);
    image[0x3EC258C]=1;
    for (std::size_t index=0; index<3; ++index) put(image,0x3800000+index*0x70+0xA0,std::int16_t{2});
    native_photo::FreezeFailure failure;
    require(native_photo::strictly_frozen(base,&failure) && failure.code==native_photo::FreezeFailureCode::none,
            "successful optional freeze diagnostics are empty");
    for(std::size_t index=0;index<3;++index)
    {
        const auto offset=0x3800000+index*0x70;
        put(image,offset+0x88,std::int64_t{41});
        require(!native_photo::strictly_frozen(base,&failure) && failure.code==native_photo::FreezeFailureCode::ticks &&
                failure.clock==index && failure.ticks==41 && failure.pauses==2,"actual tick failure retained for each clock");
        put(image,offset+0x88,std::int64_t{0});put(image,offset+0xA0,std::int16_t{0});
        require(!native_photo::strictly_frozen(base,&failure) && failure.code==native_photo::FreezeFailureCode::pauses &&
                failure.clock==index && failure.pauses==0,"actual missing pause retained for each clock");
        put(image,offset+0xA0,std::int16_t{2});
    }
    image[0x3EC258C]=0;
    require(!native_photo::strictly_frozen(base,&failure) && failure.code==native_photo::FreezeFailureCode::inactive &&
            failure.active==0,"inactive Photo distinguished from failed memory read");
    image[0x3EC258C]=1;put(image,0x3FE1088,clock+8);
    require(!native_photo::strictly_frozen(base,&failure) && failure.code==native_photo::FreezeFailureCode::manager_mismatch &&
            failure.manager==clock && failure.alias==clock+8,"exact manager mismatch retained");
    put(image,0x3FE1088,clock);
    require(!native_photo::strictly_frozen(0,&failure) && failure.code==native_photo::FreezeFailureCode::active_read,
            "failed native field read identified without a second attempt");

    alignas(16) std::array<std::uint8_t,0x300> data{};
    alignas(16) std::array<std::uint8_t,0x6000> hierarchy{};
    alignas(16) std::array<std::uint8_t,0x100> skeleton{},processing{};
    alignas(16) std::array<std::uint8_t,0x30> context{};
    const auto data_address=reinterpret_cast<std::uintptr_t>(data.data());
    const auto hierarchy_address=reinterpret_cast<std::uintptr_t>(hierarchy.data());
    const auto skeleton_address=reinterpret_cast<std::uintptr_t>(skeleton.data());
    put(hierarchy.data(),0x2C,std::uint32_t{64});
    put(hierarchy.data(),4,layout::hierarchy_id);
    put(hierarchy.data(),0x10,std::uint16_t{651});put(hierarchy.data(),0x12,std::uint16_t{430});
    put(hierarchy.data(),0x20,std::uint32_t{512});
    std::memcpy(hierarchy.data()+512,posed.data(),sizeof(posed));
    for (std::size_t segment=0; segment<8; ++segment)
    {
        put(hierarchy.data(),64+segment*32,layout::segments[segment].named_start);
        put(hierarchy.data(),64+segment*32+0x10,layout::segments[segment].named_count);
        put(hierarchy.data(),64+segment*32+0x12,layout::segments[segment].direct_count);
    }
    put(context.data(),0,skeleton_address); put(context.data(),0x10,data_address+0x1C0);
    put(processing.data(),8,reinterpret_cast<std::uintptr_t>(context.data()));
    put(processing.data(),0x28,hierarchy_address);
    put(processing.data(),0x50,native_inputs.data());
    put(processing.data(),0x58,solved_outputs.data());
    // The original opcode 0x0F frees +0x60 before the hierarchy callback.
    // Its first 27 exported material values remain in procedural bank +0x68.
    put(processing.data(),0x60,std::uintptr_t{0});
    put(processing.data(),0x68,controls.data());
    put(hierarchy.data(),64+10,std::uint16_t{27});
    put(hierarchy.data(),64+12,std::uint16_t{0x5600});
    put(hierarchy.data(),64+20,std::uint16_t{1466});
    put(hierarchy.data(),64+22,std::uint16_t{27});
    for(unsigned i=0;i<27;++i)
    {
        put(hierarchy.data(),64+112+0x5600+i*4,std::uint16_t(i*4+1));
        put(hierarchy.data(),64+112+0x5600+i*4+2,std::uint16_t(i*4+2));
    }
    Runtime::OwnerIdentity owner{data_address,skeleton_address,hierarchy_address,123,456,789};
    live_owner=owner;
    Runtime runtime,unconfigured,overflow;
    require(!unconfigured.activate(), "cannot activate missing catalog/shared middleware configuration");
    require(!overflow.configure(std::numeric_limits<std::uintptr_t>::max()-4,image_size,fixture_library,1,&current_owner), "image overflow rejected");
    require(!runtime.configure(base,image_size,fixture_library,1,nullptr,&downstream), "missing authoritative owner resolver rejected");
    require(runtime.configure(base,image_size,fixture_library,1,&current_owner,&downstream,&detailed_owner), "runtime configured with immutable reviewed catalog");
    require(runtime.configure(base,image_size,fixture_library,1,&current_owner,&downstream,&detailed_owner), "identical configuration idempotent");
    require(!runtime.configure(base,image_size,fixture_library,1,&current_owner), "downstream cannot change after configuration");
    require(!runtime.request(0,1), "catalog alone cannot enable before shared hook ready");
    require(runtime.activate(), "host shared-hook activation accepted");
    runtime.synchronize(true,owner,nullptr);
    require(!runtime.request(1,runtime.snapshot().epoch), "out-of-range UI selection rejected");
    require(runtime.request(0,runtime.snapshot().epoch), "current epoch selection intent accepted");
    require(runtime.snapshot().selected<0, "UI does not mutate native state");
    runtime.synchronize(true,owner,nullptr);
    unsigned result=0;
    auto evaluate=[&]
    {
        const auto returned=runtime.invoke_hierarchy(&result,processing.data(),&native_evaluate);
        require(returned==&result && result==123, "native result ABI preserved");
        require(*reinterpret_cast<Joint **>(processing.data()+0x50)==native_inputs.data(), "input pointer restored before later native exports");
        return std::uint32_t{77};
    };
    for (current_segment=0; current_segment<=6; ++current_segment)
    {
        if (!facial_segment(current_segment)) continue;
        const auto &group=layout::segments[current_segment];
        put(processing.data(),0x38,hierarchy_address+64+current_segment*32);
        for (auto &joint : native_inputs) for (float &value : joint.values) value=-3;
        const auto before=native_inputs;
        expect_scratch=false; require(evaluate()==77, "unbracketed native call stays original");
        expect_scratch=true;
        require(runtime.invoke_consumer(context.data(),current_segment,evaluate)==77, "complete native consumer result preserved");
        for (std::size_t local=0; local<group.named_count; ++local)
        {
            if (local<group.direct_count)
            {
                require(!std::memcmp(&native_inputs[local],&before[local],sizeof(Joint)), "direct native input/cache remains byte exact");
                const auto &expected=owns(mask.data(),current_segment,local) ? posed[group.direct_start+local] : before[local];
                require(!std::memcmp(&rendered[local],&expected,sizeof(Joint)), "render sees only owned face replacement");
            }
            else require(native_inputs[local].values[11]==static_cast<float>(local)+400, "all generated tail records copied back");
        }
    }
    require(runtime.snapshot().applied_segments==0x79, "eyes and all four face segment applications recorded");

    // Native fine jobs deliberately have no root pointer. Only a matching job
    // record, exact command range and cache destination can authorize them.
    std::array<std::array<std::uint32_t,14>,8> deferred_commands{};
    std::array<native_face::deferred::CommandList,8> deferred_lists{};
    for(std::uint32_t segment=0;segment<8;++segment)
    {
        deferred_commands[segment]=native_commands(segment,data_address);
        deferred_lists[segment].commands=reinterpret_cast<std::uintptr_t>(deferred_commands[segment].data());
        deferred_lists[segment].capacity=4096;deferred_lists[segment].words=14;
    }
    native_face::deferred::Record deferred_record;
    deferred_record.data=data_address;deferred_record.skeleton=skeleton_address;
    deferred_record.lists=reinterpret_cast<std::uintptr_t>(deferred_lists.data());
    deferred_record.controls=reinterpret_cast<std::uintptr_t>(controls.data());
    deferred_record.cached_output=0x12340000;deferred_record.skin_output=0x23450000;
    deferred_record.output_lock=data_address+0x220;deferred_record.needed=0xFF;deferred_record.processed=0x8F;deferred_record.flags=2;
    std::array<std::uint8_t,0x104> deferred_batch{};
    put(deferred_batch.data(),0x80,reinterpret_cast<std::uintptr_t>(&deferred_record));
    put(deferred_batch.data(),0x100,std::int32_t{1});
    auto deferred_context=context;
    put(deferred_context.data(),0x10,std::uintptr_t{0});
    put(deferred_context.data(),0x18,deferred_record.controls);put(deferred_context.data(),0x20,std::uint32_t{1});
    put(processing.data(),8,reinterpret_cast<std::uintptr_t>(deferred_context.data()));
    auto evaluate_deferred=[&]
    {return runtime.invoke_consumer(deferred_context.data(),current_segment,evaluate,
        deferred_commands[current_segment].data(),14);};
    for(current_segment=4;current_segment<=6;++current_segment)
    {
        put(processing.data(),0x38,hierarchy_address+64+current_segment*32);
        expect_scratch=false;evaluate_deferred();
        expect_scratch=true;
        runtime.invoke_deferred_job(deferred_batch.data(),[&]{require(evaluate_deferred()==77,"exact native deferred face executes through existing hierarchy");});
    }
    current_segment=5;put(processing.data(),0x38,hierarchy_address+64+5*32);
    expect_scratch=false;
    auto reject_deferred=[&](const char *message)
    {
        const auto applied=runtime.snapshot().applied;
        runtime.invoke_deferred_job(deferred_batch.data(),[&]{evaluate_deferred();});
        require(runtime.snapshot().applied==applied,message);
    };
    deferred_record.data+=16;reject_deferred("foreign actor in same skeleton job rejected");deferred_record.data-=16;
    deferred_record.processed|=1u<<5;reject_deferred("already processed native group is never replayed");deferred_record.processed&=~(1u<<5);
    deferred_record.needed&=~(1u<<5);reject_deferred("unrequested native detail is not forced");deferred_record.needed|=1u<<5;
    deferred_commands[5][8]^=16;reject_deferred("foreign cache lock rejects owned-looking commands");deferred_commands[5][8]^=16;
    deferred_commands[5][10]--;reject_deferred("wrong named-node cache range rejected");deferred_commands[5][10]++;
    put(deferred_context.data(),0x18,std::uintptr_t{0});reject_deferred("root-zero context needs exact native controls identity");put(deferred_context.data(),0x18,deferred_record.controls);
    put(deferred_batch.data(),0x100,std::int32_t{17});reject_deferred("unbounded native job count rejected");put(deferred_batch.data(),0x100,std::int32_t{1});
    put(processing.data(),8,reinterpret_cast<std::uintptr_t>(context.data()));
    current_segment=5; put(processing.data(),0x38,hierarchy_address+64+5*32);
    expect_scratch=false;
    auto foreign=context; put(foreign.data(),0,skeleton_address+8);
    runtime.invoke_consumer(foreign.data(),5,evaluate);
    runtime.invoke_consumer(context.data(),1,evaluate);
    put(hierarchy.data(),64+5*32+0x10,std::uint16_t{88});
    runtime.invoke_consumer(context.data(),5,evaluate);
    require(runtime.snapshot().rejected==1, "wrong named count fails through exactly once");
    put(hierarchy.data(),64+5*32+0x10,std::uint16_t{107});
    runtime.request_reset(); runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().selected<0, "reset selection restored to native animation");
    native_inputs[0].values[8]=0.4321f;
    runtime.invoke_consumer(context.data(),5,evaluate);
    require(rendered[0].values[8]==0.4321f, "reset follows newest native expression instead of stale captured replay");
    // Capture is opt-in and can observe actual native animation with no custom
    // expression selected. The fake evaluator writes unique solved outputs so
    // the test distinguishes original input, selected input and final output.
    require(!runtime.request_face_capture(runtime.snapshot().epoch+1), "stale capture request rejected");
    require(runtime.request_face_capture(runtime.snapshot().epoch), "native-only capture queued");
    runtime.synchronize(true,owner,nullptr);
    auto capture_groups=[&](std::uint32_t groups)
    {
        for(current_segment=0;current_segment<7;++current_segment)if(groups&(1u<<current_segment))
        {
            const auto &group=layout::segments[current_segment];
            put(processing.data(),0x38,hierarchy_address+64+current_segment*32);
            for(std::size_t i=0;i<native_inputs.size();++i)
            {
                native_inputs[i]={};
                native_inputs[i].values[0]=native_inputs[i].values[1]=native_inputs[i].values[2]=native_inputs[i].values[7]=1;
                native_inputs[i].values[8]=static_cast<float>(group.named_start+i)*0.001f;
            }
            const auto before=native_inputs;
            const auto commands=native_commands(current_segment,data_address);
            runtime.invoke_consumer(context.data(),current_segment,evaluate,commands.data(),static_cast<std::uint32_t>(commands.size()));
            require(!std::memcmp(before.data(),native_inputs.data(),group.direct_count*sizeof(Joint)), "capture preserves every native direct input");
        }
    };
    expect_scratch=false;capture_groups(0x79);runtime.synchronize(true,owner,nullptr);
    auto captured=runtime.face_capture_snapshot();
    require(captured&&captured->status.can_save(), "native complete face available without custom selection");
    require(native_face::valid_recipe(captured->native), "actual bind fingerprint and complete native data validated");
    for(std::size_t i=0;i<native_face::control_inputs.size();++i)
        require(captured->native.material_controls[i]==controls[native_face::control_inputs[i]],
            "material values come from the verified native export bank after original input was freed");
    std::array<std::uint16_t,16> material_fields{};
    std::memcpy(material_fields.data(),hierarchy.data()+64,sizeof(material_fields));
    std::array<float,27> material_values{};
    put(processing.data(),0x68,std::uintptr_t{0});
    put(processing.data(),0x60,controls.data());
    require(!native_face::capture_material_controls(reinterpret_cast<std::uintptr_t>(processing.data()),
        hierarchy_address+64,material_fields,material_values),"missing export bank never falls back to old animation inputs");
    put(processing.data(),0x60,std::uintptr_t{0});put(processing.data(),0x68,controls.data());
    put(hierarchy.data(),64+112+0x5600,std::uint16_t{2});
    require(!native_face::capture_material_controls(reinterpret_cast<std::uintptr_t>(processing.data()),
        hierarchy_address+64,material_fields,material_values),"changed scalar destination mapping rejects capture");
    put(hierarchy.data(),64+112+0x5600,std::uint16_t{1});
    for(std::size_t i=0;i<native_face::slots().size();++i)
    {
        const auto x=static_cast<float>(native_face::slots()[i].named)*0.001f;
        require(captured->native.joints[i].values[8]==x && captured->expression.joints[i].values[8]==x, "native-only capture has no invented face input");
        require(captured->final_solved[i].values[0]==x+1, "capture reads final native solved result after identity sentinel");
    }
    const auto native_recipe=captured->native;
    native_face::PreparedGeometry prepared;
    require(native_face::prepare_geometry(native_recipe,native_recipe.fingerprint,prepared)==native_face::PrepareResult::ready,
            "complete exact native recipe prepares all facial inputs");
    const auto prepared_before=prepared;
    auto wrong_fingerprint=native_recipe.fingerprint;wrong_fingerprint.bind_sha256[0]^=1;
    require(native_face::prepare_geometry(native_recipe,wrong_fingerprint,prepared)==native_face::PrepareResult::different_hierarchy,
            "same named skeleton with different bind bytes cannot receive saved face");
    require(!std::memcmp(&prepared,&prepared_before,sizeof(prepared)),"failed preparation is transactional");
    auto invalid_recipe=native_recipe;invalid_recipe.joints[0].values[7]=NAN;
    require(native_face::prepare_geometry(invalid_recipe,native_recipe.fingerprint,prepared)==native_face::PrepareResult::invalid_recipe,
            "nonfinite native input never reaches scratch");
    require(!runtime.request_native_face(invalid_recipe,7,runtime.snapshot().epoch),"invalid saved recipe request rejected");
    require(!runtime.request_native_face(native_recipe,0,runtime.snapshot().epoch),"zero saved identity rejected");
    require(!runtime.request_native_face(native_recipe,7,runtime.snapshot().epoch+1),"stale native replay request rejected");
    auto copied_recipe=native_recipe;
    for(auto &joint:copied_recipe.joints)joint.values[8]+=0.375f;
    const auto wanted_recipe=copied_recipe;
    require(runtime.request_native_face(copied_recipe,7,runtime.snapshot().epoch),"saved native face queued as owned copy");
    require(runtime.snapshot().native_saved_id==0&&runtime.snapshot().replay_state==native_face::ReplayState::queued,
            "UI queue does not immediately change worker selection");
    for(unsigned component:{0u,7u,8u})
    {
        auto unsafe=native_recipe;unsafe.joints[1].values[component]=component==7 ? 2.0f : 100000.0f;
        native_face::ReplayValidation rejected;
        require(native_face::valid_recipe(unsafe),"raw archival predicate remains unchanged");
        require(!runtime.request_native_face(unsafe,99,runtime.snapshot().epoch,&rejected),
                "extreme archived values reject before replacing queued valid face");
        require(!rejected&&rejected.input==native_face::slots()[1].input,
                "replay rejection reports exact owned direct input");
        require(runtime.snapshot().replay_state==native_face::ReplayState::queued,
                "failed request preserves existing queue status");
    }
    copied_recipe.joints[0].values[8]=999;
    runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().native_saved_id==7&&runtime.snapshot().selected<0&&
            runtime.snapshot().replay_state==native_face::ReplayState::geometry_only,
            "game update selects native geometry with explicit material limitation");
    expect_scratch=true;
    for(current_segment=0;current_segment<=6;++current_segment)if(facial_segment(current_segment))
    {
        const auto &group=layout::segments[current_segment];
        put(processing.data(),0x38,hierarchy_address+64+current_segment*32);
        const auto before=native_inputs;
        runtime.invoke_consumer(context.data(),current_segment,evaluate);
        for(std::size_t i=0;i<native_face::slots().size();++i)
        {
            const auto &slot=native_face::slots()[i];if(slot.segment!=current_segment)continue;
            require(!std::memcmp(&rendered[slot.local],&wanted_recipe.joints[i],sizeof(Joint)),
                    "saved face replays exact copied native eyes jaw tongue and fine inputs");
        }
        require(!std::memcmp(before.data(),native_inputs.data(),group.direct_count*sizeof(Joint)),
                "saved replay does not contaminate original animation input cache");
    }
    require(runtime.snapshot().applied_segments==0x79,"saved geometry owns complete face mask79");
    auto unsafe_applied=native_recipe;unsafe_applied.joints[2].values[8]=100000;
    require(!runtime.request_native_face(unsafe_applied,99,runtime.snapshot().epoch),
            "unsafe saved data cannot replace applied face");
    runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().native_saved_id==7&&runtime.snapshot().replay_state==native_face::ReplayState::geometry_only,
            "rejected replay preserves previous active face after native update");
    auto mismatched_recipe=native_recipe;mismatched_recipe.fingerprint=wrong_fingerprint;
    require(runtime.request_native_face(mismatched_recipe,8,runtime.snapshot().epoch),"bind verification deferred from UI to game update");
    runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().native_saved_id==7&&runtime.snapshot().replay_state==native_face::ReplayState::different_hierarchy,
            "rejected hierarchy preserves last applied selection");
    runtime.request_reset();runtime.synchronize(true,owner,nullptr);
    require(!runtime.snapshot().native_saved_id&&runtime.snapshot().replay_state==native_face::ReplayState::idle,
            "reset releases saved native geometry");
    expect_scratch=false;
    require(runtime.request(0,runtime.snapshot().epoch), "custom expression for comparison");
    require(runtime.request_face_capture(runtime.snapshot().epoch), "comparison capture queued");
    runtime.synchronize(true,owner,nullptr);expect_scratch=true;capture_groups(0x79);runtime.synchronize(true,owner,nullptr);
    captured=runtime.face_capture_snapshot();
    require(captured&&captured->status.can_save()&&captured->status.expression_index==0, "comparison records selected expression identity");
    for(std::size_t i=0;i<native_face::slots().size();++i)
    {
        const auto &slot=native_face::slots()[i];
        require(captured->native.joints[i].values[8]==static_cast<float>(slot.named)*0.001f, "capture keeps unmodified native baseline behind custom face");
        require(captured->expression.joints[i].values[8]==posed[slot.input].values[8], "expression-stage recipe captured separately");
        require(captured->final_solved[i].values[0]==posed[slot.input].values[8]+1, "final solved follows expression input");
    }
    require(runtime.request_face_capture(runtime.snapshot().epoch), "coarse LOD diagnostic queued");
    runtime.synchronize(true,owner,nullptr);capture_groups(9);runtime.synchronize(true,owner,nullptr);
    captured=runtime.face_capture_snapshot();
    require(!captured&&runtime.face_capture_status().state==native_face::State::collecting&&runtime.face_capture_status().segments==9,
        "coarse native face waits for deferred groups and cannot be mislabeled a complete save");
    require(runtime.request_face_capture(runtime.snapshot().epoch), "invalid native hierarchy test queued");
    runtime.synchronize(true,owner,nullptr);put(hierarchy.data(),0x12,std::uint16_t{429});capture_groups(1);
    require(runtime.face_capture_status().state==native_face::State::invalid_data&&!runtime.face_capture_snapshot(), "unsupported bind fingerprint cancels capture without changing rendering");
    put(hierarchy.data(),0x12,std::uint16_t{430});
    current_segment=5;put(processing.data(),0x38,hierarchy_address+64+5*32);expect_scratch=false;
    require(runtime.request(0,runtime.snapshot().epoch), "reenable for thaw test"); runtime.synchronize(true,owner,nullptr);
    const auto old_epoch=runtime.snapshot().epoch;
    put(image,0x3800000+0x80,0.016f);
    runtime.invoke_consumer(context.data(),5,evaluate);
    require(runtime.snapshot().selected<0 && runtime.snapshot().epoch!=old_epoch, "actual native thaw invalidates selection before use");
    const auto thaw_failure=runtime.snapshot();
    require(thaw_failure.invalidation==Runtime::Invalidation::clocks_not_frozen &&
            thaw_failure.invalidation_segment==5 && thaw_failure.invalidation_epoch==old_epoch &&
            thaw_failure.freeze_failure.code==native_photo::FreezeFailureCode::delta &&
            thaw_failure.freeze_failure.clock==0 && thaw_failure.freeze_failure.delta==0.016f &&
            thaw_failure.freeze_failure.ticks==0 && thaw_failure.freeze_failure.pauses==2 &&
            thaw_failure.invalidated_owner==owner,"worker retains exact failing clock sample and owner");
    put(image,0x3800000+0x80,0.0f); runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().invalidation==Runtime::Invalidation::clocks_not_frozen,
            "later valid Photo update retains the worker failure reason");
    require(!runtime.request(0,old_epoch), "stale UI cannot reactivate after thaw");
    require(runtime.request(0,runtime.snapshot().epoch), "fresh explicit selection accepted"); runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().invalidation==Runtime::Invalidation::none,"fresh selection clears prior failure diagnostics");
    require(runtime.request_native_face(native_recipe,9,runtime.snapshot().epoch),"saved face replaces imported selection for release barrier test");
    runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().native_saved_id==9&&runtime.snapshot().selected<0,"saved selection and imported selection are exclusive");
    expect_scratch=true;
    put(processing.data(),8,reinterpret_cast<std::uintptr_t>(deferred_context.data()));
    std::atomic<bool> started{false},finish{false};
    auto worker=std::async(std::launch::async,[&]
    {
        std::uint32_t returned=0;
        runtime.invoke_deferred_job(deferred_batch.data(),[&]
        {
            returned=runtime.invoke_consumer(deferred_context.data(),5,[&]
            {
                evaluate(); started.store(true);
                while (!finish.load()) SwitchToThread();
                return std::uint32_t{91};
            },deferred_commands[5].data(),14);
        });
        return returned;
    });
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while (!started.load() && std::chrono::steady_clock::now()<deadline) SwitchToThread();
    require(started.load(), "consumer reached later world/skinning export");
    auto release=std::async(std::launch::async,[&] { runtime.release(); });
    require(release.wait_for(std::chrono::milliseconds(30))==std::future_status::timeout, "Space/exit release waits through deferred native cache/skinning work");
    finish.store(true); require(worker.get()==91, "consumer completes intact"); release.get();
    expect_scratch=false;runtime.invoke_deferred_job(deferred_batch.data(),[&]{evaluate_deferred();});
    put(processing.data(),8,reinterpret_cast<std::uintptr_t>(context.data()));
    expect_scratch=false; runtime.invoke_consumer(context.data(),5,evaluate);
    require(runtime.snapshot().selected<0 && !runtime.snapshot().native_saved_id && !runtime.snapshot().frozen,
            "released queued consumer cannot retain imported or saved expression");
    runtime.synchronize(true,owner,nullptr);
    require(runtime.request(0,runtime.snapshot().epoch), "intent before actor replacement");
    ++owner.player_generation; runtime.synchronize(true,owner,nullptr);
    require(runtime.snapshot().selected<0, "actor generation change rejects old pending intent");
    live_owner=owner;
    require(runtime.request(0,runtime.snapshot().epoch), "select current actor before worker race"); runtime.synchronize(true,owner,nullptr);
    ++live_owner.player_generation;
    const auto race_epoch=runtime.snapshot().epoch;
    runtime.invoke_consumer(context.data(),5,evaluate);
    require(runtime.snapshot().selected<0 && runtime.snapshot().epoch!=race_epoch, "worker rejects generation replacement before next Photo synchronization");
    require(runtime.snapshot().invalidation==Runtime::Invalidation::owner_not_proven &&
            runtime.snapshot().freeze_failure.code==native_photo::FreezeFailureCode::none &&
            runtime.snapshot().invalidation_epoch==race_epoch,
            "actor proof failure is distinguished from frozen-clock failure");
    require(runtime.snapshot().owner_failure.code==OwnerFailureCode::mismatch &&
            runtime.snapshot().owner_failure.address==0x10000 && runtime.snapshot().owner_failure.width==4 &&
            runtime.snapshot().owner_failure.actual==live_owner.player_generation &&
            runtime.snapshot().owner_failure.expected==owner.player_generation,
            "exact callback owner failure is retained without querying the actor again");
    // The tongue editor works on an original game/cutscene expression without
    // a selected pack. Its jaw and all non-tongue inputs must remain exact while editing.
    runtime.release();live_owner=owner;runtime.synchronize(true,owner,nullptr);
    current_segment=3;put(processing.data(),0x38,hierarchy_address+64+3*32);
    for(auto &joint:native_inputs){joint={};joint.values[0]=joint.values[1]=joint.values[2]=joint.values[7]=1;}
    const auto original_tongue_inputs=native_inputs;
    tongue::Angles tongue_angles{};tongue_angles[2][0]=20;
    require(runtime.edit_tongue({tongue_angles,0},runtime.snapshot().epoch,true),"five-bone tongue editor accepts native cutscene without pack");
    require(runtime.tongue_snapshot().editing&&!runtime.request_face_capture(runtime.snapshot().epoch),"capture waits for the active tongue gesture to finish");
    expect_scratch=true;runtime.invoke_consumer(context.data(),3,evaluate);
    const auto edited_tongue=rendered;
    require(std::memcmp(&edited_tongue[0],&original_tongue_inputs[0],sizeof(Joint))==0,"active tongue gesture keeps the original mouth pose");
    require(!std::memcmp(native_inputs.data(),original_tongue_inputs.data(),72*sizeof(Joint)),"tongue gesture leaves native cache exact");
    runtime.end_tongue_edit();runtime.invoke_consumer(context.data(),3,evaluate);
    require(!runtime.tongue_snapshot().editing&&!std::memcmp(&rendered[0],&original_tongue_inputs[0],sizeof(Joint)),"jaw remains exact after gesture end");
    require(!std::memcmp(&rendered[1],&edited_tongue[1],3*sizeof(Joint)),"edited tongue persists when the gesture ends");
    require(runtime.edit_tongue({},runtime.snapshot().epoch,false),"tongue reset accepted");
    expect_scratch=false;runtime.invoke_consumer(context.data(),3,evaluate);
    require(!std::memcmp(rendered.data(),original_tongue_inputs.data(),72*sizeof(Joint)),"tongue reset restores all original face inputs");
    require(runtime.edit_tongue({},runtime.snapshot().epoch,true),"zero-angle gesture is accepted without changing the mouth");
    expect_scratch=false;runtime.invoke_consumer(context.data(),3,evaluate);
    std::this_thread::sleep_for(std::chrono::milliseconds(270));
    expect_scratch=false;runtime.invoke_consumer(context.data(),3,evaluate);
    require(!runtime.tongue_snapshot().editing&&!std::memcmp(rendered.data(),original_tongue_inputs.data(),72*sizeof(Joint)),"lost UI heartbeat expires the capture edit guard without changing the face");
    require(runtime.edit_tongue({{},20},runtime.snapshot().epoch,true),"outward extension works without bone rotation or a selected expression pack");
    expect_scratch=true;runtime.invoke_consumer(context.data(),3,evaluate);
    require(!std::memcmp(&rendered[0],&original_tongue_inputs[0],sizeof(Joint)),"extension preserves the frozen native jaw");
    require(std::abs(rendered[1].values[10]-original_tongue_inputs[1].values[10])>.01f,"extension moves the tongue root outward");
    runtime.end_tongue_edit();runtime.invoke_consumer(context.data(),3,evaluate);
    require(runtime.tongue_snapshot().controls.extension_mm==20,"extension persists when editing ends");
    const auto tongue_epoch=runtime.snapshot().epoch;runtime.release();
    require(!runtime.edit_tongue({tongue_angles,0},tongue_epoch,true),"Space rejects stale tongue gesture");
    runtime.synchronize(true,owner,nullptr);
    require(tongue::zero(runtime.tongue_snapshot().controls.angles),"new frozen session cannot inherit old tongue edits");
    require(native_calls==downstream_calls, "middleware always delegates native evaluation exactly once");
    VirtualFree(image,0,MEM_RELEASE);
    std::printf("Expressions: %u checks passed (294 face inputs plus2 eyes, generated-tail capacity, protected joints/controls, native reset, actor epochs, middleware ABI and whole-consumer release).\n",checks.load());
}
