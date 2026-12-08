#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <functional>
static const void *watched_command_buffer=nullptr;
static unsigned command_mapping_queries=0;
static SIZE_T command_query_fixture(LPCVOID address,PMEMORY_BASIC_INFORMATION info,SIZE_T size)
{
    if(address==watched_command_buffer)++command_mapping_queries;
    return ::VirtualQuery(address,info,size);
}
static std::function<void(std::uintptr_t,std::size_t)> after_publication_read;
static BOOL publication_read_fixture(HANDLE process,LPCVOID address,LPVOID out,SIZE_T size,SIZE_T *copied)
{
    const BOOL result=::ReadProcessMemory(process,address,out,size,copied);
    if(result&&after_publication_read)after_publication_read(reinterpret_cast<std::uintptr_t>(address),size);
    return result;
}
#define ReadProcessMemory publication_read_fixture
#define VirtualQuery command_query_fixture
#include "../src/body_pose_runtime.hpp"
#undef VirtualQuery
#undef ReadProcessMemory
#include "../src/native_photo_callback.hpp"
#include "../src/pose_editor_store.hpp"
#include "../src/pose_library_bridge.hpp"
#include "fixtures/native_body_pose_v2.generated.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <thread>
#include <future>
#include <chrono>
#include <fstream>

static void require(bool value, const char *message)
{
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
static unsigned publication_checks=0;
static bool revoke_before_face_publication()
{
    if(++publication_checks==2){native_photo_callback::ExitFence exit;}
    return native_photo_callback::authorized();
}

static constexpr std::uint32_t native_words[] = {
    0x00020000, 0xABC00000, 0x00020001, 0xABC00001,
    0x00040002, 0, 1, 0xABC00002, 0x00020009, 0,
    0x00020003, 0xABC00003, 0x00020004, 0xABC00004,
    0x0004000F, 0xABC0000F, 0, 0, 0x00020005, 0xABC00005
};
static int base_phase = 0;
static body_pose::JointParams *cache_target = nullptr;
static void producer_fixture(body_pose::CommandList *list, const void *, std::uint32_t)
{
    std::memcpy(list->data, native_words, sizeof(native_words));
    list->size = std::size(native_words);
    if (base_phase)
    {
        // Native full-copy sits after the animation phase. Native output then
        // writes back into that SAME cache, which the adapter must preserve.
        list->size = 14;
        if (base_phase == 2)
        {
            std::uint32_t full[]{0x0006000E, 0, 0, 0, 0, 0};
            std::memcpy(full + 2, &cache_target, 8);
            std::memcpy(list->data + list->size, full, sizeof(full)); list->size += 6;
        }
        std::uint32_t output[]{0x0006001B, 0, 0, 0, 0, 89};
        std::memcpy(output + 2, &cache_target, 8);
        std::memcpy(list->data + list->size, output, sizeof(output)); list->size += 6;
        list->data[list->size++] = 0x00020005; list->data[list->size++] = 0;
    }
}
static const std::uint8_t *last_mask = nullptr;
static const body_pose::JointParams *last_joints = nullptr;
static void *expected_args[4]{};
static std::uint32_t expected_segment = 2;
static std::uintptr_t evaluator_address = 0;
static void *native_pose_stack = nullptr;
static std::array<body_pose::JointParams, 89> native_input{}, rendered_input{};
static void *capture_processing=nullptr;
static unsigned captured_hierarchy_calls=0;
static void *capture_hierarchy_fixture(void *result,void *)
{++captured_hierarchy_calls;return result;}
static std::atomic<bool> block_interpret{false}, entered_interpret{false}, continue_interpret{false};
static void *evaluator_fixture(void *result, void *, std::uint32_t, const body_pose::JointParams *joints, const float *, const std::uint8_t *masks)
{
    last_mask = masks;
    last_joints = joints;
    *static_cast<std::uint32_t *>(result) = 0;
    return result;
}
static std::uint32_t interpreter_fixture(std::uint32_t *words, std::uint32_t count, void *context,
                                        std::uint32_t segment, void *arg5, void *arg6, void *arg7)
{
    require(context == expected_args[0] && segment == expected_segment && arg5 == expected_args[1] &&
            arg6 == expected_args[2] && arg7 == expected_args[3], "seven-argument ABI preserved");
    if(capture_processing)
    {
        std::uint32_t result=0;
        require(body_pose::Runtime::invoke_retained_scale(&result,capture_processing,&capture_hierarchy_fixture)==&result,
            "game capture preserves the original hierarchy call and return");
    }
    for (std::uint32_t offset = 0; offset < count; offset += words[offset] >> 16)
        if (words[offset] == 0x000A000A) std::memcpy(&last_mask, words + offset + 8, 8);
    if (base_phase)
    {
        auto working = native_input;
        for (std::uint32_t offset = 0; offset < count; offset += words[offset] >> 16)
        {
            if (words[offset] == 0x000A000A)
            {
                const body_pose::JointParams *joints = nullptr;
                const float *controls = nullptr;
                const std::uint8_t *masks = nullptr;
                std::memcpy(&joints, words + offset + 4, 8); std::memcpy(&controls, words + offset + 6, 8); std::memcpy(&masks, words + offset + 8, 8);
                using Evaluate = void *(*)(void *, void *, std::uint32_t, const body_pose::JointParams *, const float *, const std::uint8_t *);
                std::uint32_t result = 999;
                require(reinterpret_cast<Evaluate>(evaluator_address)(&result, native_pose_stack, 1, joints, controls, masks) == &result && !result,
                        "six-argument baseline capture hook preserves native evaluator ABI");
                // Consume what the original evaluator actually RECEIVED from
                // the hook. Using the command's immutable input pointer here
                // would falsely pass while ignoring every interactive edit.
                body_pose::PoseDescriptor p{last_mask, last_joints, controls, body_pose::hierarchy_id, 0};
                for (std::size_t i = 0; i < 89; ++i) if (body_pose::owns_base_joint(p, i)) working[i] = last_joints[i];
            }
            else if (words[offset] == 0x0006000E)
            {
                const body_pose::JointParams *source = nullptr; std::memcpy(&source, words + offset + 2, 8);
                std::memcpy(working.data(), source, sizeof(working));
            }
            else if (words[offset] == 0x0006001B)
            {
                body_pose::JointParams *destination = nullptr; std::memcpy(&destination, words + offset + 2, 8);
                std::memcpy(destination, working.data(), sizeof(working));
                destination[0].values[8] = 999; // Native unowned result must survive.
            }
        }
        rendered_input = working;
    }
    if (block_interpret.load())
    {
        entered_interpret.store(true);
        const auto deadline = GetTickCount64() + 5000;
        while (!continue_interpret.load() && GetTickCount64() < deadline) SwitchToThread();
        require(continue_interpret.load(), "isolated native consumer is unblocked within five seconds");
    }
    return 0x1234ABCD;
}

template<class T> static void put(std::uintptr_t address, T value) { std::memcpy(reinterpret_cast<void *>(address), &value, sizeof(value)); }
static void jump(std::uint8_t *at, const void *target)
{
    at[0] = 0x48; at[1] = 0xB8;
    std::memcpy(at + 2, &target, 8);
    at[10] = 0xFF; at[11] = 0xE0;
}

int main(int argc,char **argv)
{
    const bool chapter2=argc>1&&std::string_view(argv[1])=="--chapter2";
    diagnostic_history::recorder.configure(std::filesystem::path("build")/
        ("history-runtime-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64())),nullptr);
    diagnostic_history::recorder.drain();
    alignas(16) static body_pose::JointParams joints[body_pose::joint_count]{};
    alignas(16) static float controls[body_pose::control_count]{};
    alignas(16) static std::uint8_t masks[body_pose::validity_bytes]{};
    // Real V2 pose18 supplies valid rotations, bone lengths and bind fields.
    // Synthetic zero joints cannot exercise the editor's validated rig path.
    const auto &v2 = *body_pose::library::entries[34].descriptor;
    std::memcpy(joints, v2.joints, sizeof(joints));
    std::memcpy(controls, v2.controls, sizeof(controls));
    pose_editor::Joints immutable_source{};
    std::memcpy(immutable_source.data(), joints, sizeof(joints));
    std::memcpy(masks, body_pose::allowed_body_mask.data(), sizeof(masks));
    const body_pose::PoseDescriptor descriptor{masks, joints, controls, body_pose::hierarchy_id, 0};
    const body_pose::PoseView library[]{{"Fixture pose", &descriptor}};
    std::array<std::uint32_t, 128> buffer{};
    body_pose::CommandList list{buffer.data(), 128, 0, 0, 0, nullptr};

    producer_fixture(&list, nullptr, 0);
    auto pristine = buffer;
    require(body_pose::append_pose(list, descriptor) == body_pose::EditResult::inserted, "insert complete animation group");
    require(list.size == std::size(native_words) + 16 && buffer[6] == 2, "slot capacity and word count");
    require(buffer[10] == 0x000A000A && buffer[11] == 1 && buffer[20] == 0x00060007 &&
            buffer[21] == 0 && buffer[22] == 1 && buffer[23] == 0 && buffer[24] == 1 &&
            buffer[25] == 0x3F800000, "exact native pose/blend encoding");
    require(std::equal(pristine.begin() + 10, pristine.begin() + 20, buffer.begin() + 26), "rig commands and reserved words preserved");
    producer_fixture(&list, nullptr, 0); pristine = buffer;
    list.capacity = list.size + 15;
    require(body_pose::append_pose(list, descriptor) == body_pose::EditResult::insufficient_capacity && buffer == pristine &&
            list.size == std::size(native_words), "insufficient capacity is a byte-for-byte no-op");
    list.capacity = 128;
    for (std::size_t position : {std::size_t{0}, std::size_t{4}, std::size_t{10}, std::size_t{12}, std::size_t{18}})
    {
        producer_fixture(&list, nullptr, 0); buffer[position] = 0; pristine = buffer;
        require(body_pose::append_pose(list, descriptor) == body_pose::EditResult::malformed && buffer == pristine,
                "truncated/malformed structure is a byte-for-byte no-op");
    }

    constexpr std::size_t image_size = 0x6C68000;
    auto *image = static_cast<std::uint8_t *>(VirtualAlloc(nullptr, image_size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    require(image != nullptr, "fixture image");
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    // Exact original prologue instructions, followed by restoring them and
    // tail-calling a deterministic fixture. Only this child process is patched.
    const std::uint8_t producer_code[]{0x4C,0x8B,0xDC,0x53,0x56,0x41,0x55,0x41,0x56,0x48,0x81,0xEC,0xE8,0x08,0,0,
                                      0x48,0x81,0xC4,0xE8,0x08,0,0,0x41,0x5E,0x41,0x5D,0x5E,0x5B};
    const std::uint8_t interpreter_code[]{0x40,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
                                         0x41,0x5F,0x41,0x5E,0x41,0x5D,0x41,0x5C,0x5F,0x5E,0x5D};
    const std::uint8_t evaluator_code[]{0x4C,0x89,0x4C,0x24,0x20,0x56,0x48,0x83,0xEC,0x60,0x48,0x83,0xC4,0x60,0x5E};
    std::memcpy(image + 0x1A8FCF0, producer_code, sizeof(producer_code));
    jump(image + 0x1A8FCF0 + sizeof(producer_code), reinterpret_cast<void *>(&producer_fixture));
    std::memcpy(image + 0x1AB97C0, interpreter_code, sizeof(interpreter_code));
    jump(image + 0x1AB97C0 + sizeof(interpreter_code), reinterpret_cast<void *>(&interpreter_fixture));
    std::memcpy(image + 0x217D280, evaluator_code, sizeof(evaluator_code));
    jump(image + 0x217D280 + sizeof(evaluator_code), reinterpret_cast<void *>(&evaluator_fixture));
    FlushInstructionCache(GetCurrentProcess(), image, image_size);

    body_pose::Runtime bad_mask;
    masks[16] = 1;
    require(!bad_mask.install(base, image_size, library, 1), "reject facial float validity"); masks[16] = 0;
    body_pose::Runtime bad_joint;
    masks[0] = 1;
    require(!bad_joint.install(base, image_size, library, 1), "reject non-anatomical base joint"); masks[0] = 0;
    body_pose::Runtime bad_signature;
    image[0x1AB97C0] ^= 1;
    require(!bad_signature.install(base, image_size, library, 1) && image[0x1A8FCF0] == 0x4C, "reject signature before any patch");
    image[0x1AB97C0] ^= 1;
    body_pose::Runtime runtime;
    static expression_pose::Runtime expressions;
    const body_pose::PoseDescriptor face_descriptor{expression_pose::layout::allowed_face_mask,joints,controls,
        body_pose::hierarchy_id,0};
    const body_pose::PoseView face_library[]{{"Ownership fixture face",&face_descriptor}};
    require(expressions.configure(base,image_size,face_library,1,&body_pose::Runtime::current_face_owner,nullptr,
        &body_pose::Runtime::current_face_owner_diagnostic)&&expressions.activate(),"configure actual face owner middleware");
    require(runtime.set_expressions(&expressions),"body publishes exact observed owner to face middleware");
    const std::string_view source_ids[]{pose_editor::rig::source_ids[34]};
    require(runtime.set_editor_sources(source_ids, 1), "editor provenance configured before hooks");
    require(runtime.install(base, image_size, library, 1), runtime.error());
    require(runtime.install(base, image_size, library, 1), "idempotent install");

    std::vector<std::uint8_t> clock(0x300), player(0x200), indirect(0x20), anim(0x40), data(0x300), skeleton(0x50), hierarchy(0x8000), cinema(0xC0);
    auto ptr = [](auto &v) { return reinterpret_cast<std::uintptr_t>(v.data()); };
    put(base + 0x37E0250, ptr(clock)); put(base + 0x3FE1088, ptr(clock)); put(ptr(clock), base + 0x28FB968);
    put(base + 0x3EEBE80, ptr(indirect)); put(base + 0x3EEBE88, std::uint32_t{17}); put(ptr(indirect) + 8, ptr(player));
    const std::uint32_t player_type=chapter2?0x1AF14BC6u:0x3F334972u;
    put(ptr(player), base + 0x2A4BFE8); put(ptr(player) + 0xBC, std::uint32_t{17}); put(ptr(player) + 0x170, player_type);
    put(ptr(player) + 0x1A0, ptr(anim)); put(ptr(anim) + 0x20, ptr(data)); put(ptr(data) + 0x18, ptr(skeleton));
    put(ptr(skeleton) + 0x40, ptr(hierarchy)); put(ptr(data) + 0x20, ptr(hierarchy)); put(ptr(data) + 0xF0, ptr(skeleton));
    const auto object_root = eye_gaze::identity();
    put(ptr(data) + 0x1C0, object_root);
    put(ptr(hierarchy) + 4, body_pose::hierarchy_id); put(ptr(hierarchy) + 0x10, std::uint16_t{651});
    put(ptr(hierarchy) + 0x12, std::uint16_t{430}); put(ptr(hierarchy) + 0x14, std::uint16_t{27}); hierarchy[0x16] = 8;
    put(base + 0x6C66478, ptr(cinema));
    const eye_gaze::OwnerIdentity face_owner{ptr(data),ptr(skeleton),ptr(hierarchy),17,0,0};
    expression_pose::OwnerFailure owner_failure;
    put(ptr(player)+0x170,std::uint32_t{0xDEADBEEF});
    require(!body_pose::Runtime::current_face_owner(face_owner),"unreviewed outfit identity stays unavailable");
    put(ptr(player)+0x170,player_type);
    put(ptr(hierarchy)+4,std::uint32_t{0xDEADBEEF});
    require(!body_pose::Runtime::current_face_owner(face_owner),"known outfit cannot bypass the exact body hierarchy");
    put(ptr(hierarchy)+4,body_pose::hierarchy_id);
    require(body_pose::Runtime::current_face_owner(face_owner) &&
            body_pose::Runtime::current_face_owner_diagnostic(face_owner,owner_failure) &&
            owner_failure.code==expression_pose::OwnerFailureCode::none,"owner diagnostic preserves valid resolver behavior");
    put(ptr(player)+0xBC,std::uint32_t{18});
    require(!body_pose::Runtime::current_face_owner(face_owner) &&
            !body_pose::Runtime::current_face_owner_diagnostic(face_owner,owner_failure) &&
            owner_failure.code==expression_pose::OwnerFailureCode::mismatch && owner_failure.address==ptr(player)+0xBC &&
            owner_failure.width==4 && owner_failure.actual==18 && owner_failure.expected==17,
            "owner diagnostic captures exact original generation mismatch");
    put(ptr(player)+0xBC,std::uint32_t{17});put(ptr(data)+0xF0,std::uintptr_t{0});
    require(!body_pose::Runtime::current_face_owner_diagnostic(face_owner,owner_failure) &&
            owner_failure.address==ptr(data)+0xF0 && owner_failure.actual==0 && owner_failure.expected==ptr(skeleton),
            "owner diagnostic identifies secondary skeleton mismatch");
    put(ptr(data)+0xF0,ptr(skeleton));put(ptr(anim)+0x20,std::uintptr_t{0});
    require(!body_pose::Runtime::current_face_owner_diagnostic(face_owner,owner_failure) &&
            owner_failure.code==expression_pose::OwnerFailureCode::read && owner_failure.address==0x18,
            "owner diagnostic distinguishes failed guarded read from identity mismatch");
    put(ptr(anim)+0x20,ptr(data));put(ptr(cinema)+0x90,std::uint32_t{7});
    require(!body_pose::Runtime::current_face_owner_diagnostic(face_owner,owner_failure) &&
            owner_failure.address==ptr(cinema)+0x90 && owner_failure.actual==7 && owner_failure.expected==0,
            "validated actor still reports exact changed cinematic generation");
    put(ptr(cinema)+0x90,std::uint32_t{0});
    alignas(16) std::array<std::uint8_t, 0x80> context{};
    put(reinterpret_cast<std::uintptr_t>(context.data()), ptr(data));
    put(reinterpret_cast<std::uintptr_t>(context.data()) + 8, ptr(skeleton)); context[0x10] = 1;
    expected_args[0] = context.data(); expected_args[1] = image + 2; expected_args[2] = image + 3; expected_args[3] = image + 4;
    using Produce = void (*)(body_pose::CommandList *, const void *, std::uint32_t);
    using Interpret = std::uint32_t (*)(std::uint32_t *, std::uint32_t, void *, std::uint32_t, void *, void *, void *);
    auto produce = reinterpret_cast<Produce>(base + 0x1A8FCF0);
    auto interpret = reinterpret_cast<Interpret>(base + 0x1AB97C0);
    evaluator_address = base + 0x217D280;
    auto consume = [&] { return interpret(buffer.data(), list.size, context.data(), expected_segment, expected_args[1], expected_args[2], expected_args[3]); };
    auto await_consumer = [&]
    {
        const auto deadline = GetTickCount64() + 5000;
        while (!entered_interpret.load() && GetTickCount64() < deadline) SwitchToThread();
        require(entered_interpret.load(), "isolated native consumer enters within five seconds");
    };
    auto build = [&] { list.size = 0; produce(&list, context.data(), expected_segment); };
    auto select = [&] { require(runtime.request(0, runtime.snapshot().epoch), "request fresh pose"); runtime.synchronize(nullptr); require(runtime.snapshot().selected == 0, "pose accepted while frozen"); };
    runtime.synchronize(nullptr);
    require(!runtime.request(0, runtime.snapshot().epoch), "outside Photo request rejected");
    require(!runtime.owner_snapshot().frozen && !runtime.owner_snapshot().player,
            "inactive copied owner cannot expose stale placement identity");
    image[0x3EC258C] = 1;
    for (std::size_t i = 0; i < 3; ++i) put(ptr(clock) + 0xA0 + i * 0x70, std::int16_t{1});
    runtime.synchronize(nullptr);
    require(runtime.snapshot().frozen, "native zero deltas and pause counts prove freeze");
    pose_library_bridge::Backend bridge_backend{runtime};
    const auto idle_bridge=bridge_backend.state();
    runtime.synchronize(nullptr);
    require(idle_bridge.selected==-1&&idle_bridge.revision==0&&bridge_backend.state().revision==0,
        "idle editor release revisions cannot invalidate an unselected frozen bridge pose");
    {
        runtime.release();expressions.release();publication_checks=0;
        native_photo_callback::Scope callback(native_photo_callback::Kind::update);
        require(bool(callback),"body publication fixture owns Photo callback");
        runtime.synchronize(&revoke_before_face_publication);
        require(publication_checks==2&&runtime.snapshot().frozen&&!expressions.snapshot().frozen,
                "body forwards callback check to face after dropping its own consumer gate");
    }
    runtime.release();expressions.release();runtime.synchronize(nullptr);
    put(ptr(cinema)+0xA8,std::uint8_t{1});
    put(ptr(cinema)+0xB0,-0x4000000000000000LL);
    require(!body_pose::Runtime::current_face_owner_diagnostic(face_owner,owner_failure) &&
            owner_failure.code==expression_pose::OwnerFailureCode::unavailable &&
            owner_failure.address==ptr(cinema)+0x88,
            "initial publication gap cannot publish a false no-scene owner");
    runtime.synchronize(nullptr);
    require(!runtime.snapshot().frozen && !runtime.owner_snapshot().player &&
            !runtime.request(0,runtime.snapshot().epoch),
            "initial unresolved scene suppresses owner publication and fresh pose requests");
    put(ptr(cinema)+0xA8,std::uint8_t{0});
    runtime.synchronize(nullptr);
    require(runtime.snapshot().frozen && body_pose::Runtime::current_face_owner(face_owner),
            "settled native no-scene state remains eligible without an owned cinematic token");
    {
        std::vector<std::uint8_t> scene_node(0x20),scene(0x340),scene_state(0x20),scene_current(0x20),scene_desc(0x20),idle_desc(0x20);
        const auto scene_generation=std::uint32_t{1168};
        put(ptr(scene_node)+8,ptr(scene));put(ptr(scene),base+0x2B957A8);
        put(ptr(scene)+0xBC,scene_generation);put(ptr(scene)+0xC0,ptr(scene_state));
        put(ptr(scene_state),ptr(scene_current));put(ptr(scene_current)+0x10,ptr(scene_desc));
        put(ptr(scene_desc)+0x18,std::uint32_t{0x24AC1F3B});put(ptr(idle_desc)+0x18,std::uint32_t{0xAB2104B9});
        const auto publish=[&](bool active)
        {put(ptr(cinema)+0x88,active?ptr(scene_node):std::uintptr_t{0});put(ptr(cinema)+0x90,active?scene_generation:0u);
         put(ptr(cinema)+0xA8,std::uint8_t{1});put(ptr(cinema)+0xB0,active?std::int64_t{100}:-0x4000000000000000LL);};
        publish(true);runtime.synchronize(nullptr);select();
        require(expressions.request(0,expressions.snapshot().epoch),"queue expression on published live scene");
        runtime.synchronize(nullptr);
        const auto face_epoch=expressions.snapshot().epoch,body_epoch=runtime.snapshot().epoch;
        alignas(16) std::array<std::uint8_t,0x28> face_context{};
        put(ptr(face_context),ptr(skeleton));put(ptr(face_context)+0x10,ptr(data)+0x1C0);
        const auto worker=[&]{return expressions.invoke_consumer(face_context.data(),4,[]{return 73u;});};
        for(unsigned frame=0;frame<32;++frame)
        {
            publish(false); // Actual native1D01510 clears both manager fields.
            require(worker()==73u&&expressions.snapshot().selected==0&&expressions.snapshot().epoch==face_epoch,
                "deferred face survives empty publication slot while original scene remains alive");
            runtime.synchronize(nullptr);
            require(runtime.snapshot().selected==0&&runtime.snapshot().epoch==body_epoch&&
                expressions.snapshot().selected==0&&expressions.snapshot().epoch==face_epoch,
                "Photo synchronization retains same proven scene during empty publication interval");
            publish(true);runtime.synchronize(nullptr);
        }
        const eye_gaze::OwnerIdentity owned{ptr(data),ptr(skeleton),ptr(hierarchy),17,ptr(scene_node),scene_generation};
        // Exact live failure sequences from the read-only PID46376 production
        // bridge: native clear between pointer/generation reads and native
        // publication between them. The hook fires AFTER the copied read, so
        // both old scalar reads and the new whole-record path are exercised.
        for(bool clear:{true,false})
        {
            publish(clear);unsigned switches=0;
            after_publication_read=[&](std::uintptr_t address,std::size_t size)
            {
                if(address==ptr(cinema)+0x88&&(size==8||size==0x30)&&switches++==0)publish(!clear);
            };
            require(worker()==73u&&expressions.snapshot().selected==0&&expressions.snapshot().epoch==face_epoch,
                "native clear/publication between source reads cannot invalidate the same live scene");
            after_publication_read={};
            require(switches>=2,"live interleaving fixture exercised both publication observations");
        }
        publish(false);put(ptr(cinema)+0xB0,std::int64_t{100});
        unsigned publication_reads=0;
        after_publication_read=[&](std::uintptr_t address,std::size_t size)
        {
            if(address==ptr(cinema)+0x88&&(size==8||size==0x30)&&publication_reads++==0)publish(true);
        };
        require(body_pose::Runtime::current_face_owner(owned),
            "changing timestamp-before-handle publication is resampled before classifying a scene change");
        after_publication_read={};
        require(publication_reads>=4,"changing publication uses bounded repeated full-record observations");
        publish(true);unsigned replacement_reads=0;
        after_publication_read=[&](std::uintptr_t address,std::size_t size)
        {
            if(address==ptr(cinema)+0x88&&(size==8||size==0x30)&&replacement_reads++==0)
                put(ptr(cinema)+0x88,ptr(scene_node)+8);
        };
        require(!body_pose::Runtime::current_face_owner(owned),"observed different scene is never retried into the owned scene");
        after_publication_read={};
        require(replacement_reads==2,"different scene rejects without a grace-period retry");
        publish(true);unsigned generation_reads=0;
        after_publication_read=[&](std::uintptr_t address,std::size_t size)
        {
            if(address==ptr(cinema)+0x88&&size==0x30&&generation_reads++==0)
                put(ptr(cinema)+0x90,scene_generation+1);
        };
        require(!body_pose::Runtime::current_face_owner(owned),"observed scene generation replacement cannot be retried away");
        after_publication_read={};
        require(generation_reads==2,"generation change rejects at the first contradictory pair");
        publish(false);put(ptr(cinema)+0xB0,std::int64_t{100});unsigned unstable_reads=0;
        after_publication_read=[&](std::uintptr_t address,std::size_t size)
        {
            if(address==ptr(cinema)+0x88&&size==0x30)
            {
                publish((++unstable_reads&1)!=0);
                put(ptr(cinema)+0xB0,std::int64_t{100});
            }
        };
        require(!body_pose::Runtime::current_face_owner(owned),"continuously changing unproved publication fails closed");
        after_publication_read={};
        require(unstable_reads==6,"unresolved publication stops after three immediate observation pairs");
        publish(false);put(ptr(cinema)+0xA8,std::uint8_t{0});
        require(!body_pose::Runtime::current_face_owner(owned),"no preceding active scene cannot use publication fallback");
        put(ptr(cinema)+0xA8,std::uint8_t{1});put(ptr(cinema)+0xB0,std::int64_t{100});
        require(!body_pose::Runtime::current_face_owner(owned),"non-reset native publication timestamp cannot retain scene");
        publish(false);put(ptr(scene)+0xBC,scene_generation+1);
        require(!body_pose::Runtime::current_face_owner(owned),"empty-slot fallback rejects recycled scene generation");
        put(ptr(scene)+0xBC,scene_generation);put(ptr(scene),base+0x2BB7D50);
        require(!body_pose::Runtime::current_face_owner(owned),"empty-slot fallback rejects another process type");
        put(ptr(scene),base+0x2B957A8);put(ptr(scene_state)+8,ptr(idle_desc));
        worker();
        require(expressions.snapshot().selected<0&&expressions.snapshot().invalidation==expression_pose::Runtime::Invalidation::owner_not_proven,
            "actual face worker still invalidates original scene leaving Playing");
        put(ptr(scene_state)+8,std::uintptr_t{0});put(ptr(clock)+0x80,0.01f);
        require(!body_pose::Runtime::current_face_owner(owned),"empty-slot retention never masks actual thaw");
        put(ptr(clock)+0x80,0.0f);put(ptr(cinema)+0x88,ptr(scene_node)+8);put(ptr(cinema)+0x90,scene_generation);
        require(!body_pose::Runtime::current_face_owner(owned),"nonempty replacement handle is never retained as old scene");
        publish(false);put(ptr(cinema)+0x90,scene_generation);
        require(!body_pose::Runtime::current_face_owner(owned),"half-empty publication pair fails closed");
        publish(true);runtime.synchronize(nullptr);
        put(ptr(scene_node)+8,std::uintptr_t{0});publish(false);runtime.synchronize(nullptr);
        require(runtime.snapshot().selected<0&&expressions.snapshot().selected<0,"retired native scene releases both overrides");
        runtime.release();expressions.release();
        // The next completed native update confirms no active scene. The
        // preceding publication gap alone is no longer a no-scene proof.
        put(ptr(cinema)+0xA8,std::uint8_t{0});runtime.synchronize(nullptr);
    }
    auto placement_owner=runtime.owner_snapshot();
    require(placement_owner.frozen && placement_owner.indirect==ptr(indirect) && placement_owner.player==ptr(player) &&
            placement_owner.animation==ptr(anim) && placement_owner.data==ptr(data) &&
            placement_owner.skeleton==ptr(skeleton) && placement_owner.hierarchy==ptr(hierarchy) &&
            placement_owner.generation==17 && placement_owner.epoch==runtime.snapshot().epoch,
            "unselected frozen actor publishes complete coherent copied placement identity");
    placement_owner.data=0;
    require(runtime.owner_snapshot().data==ptr(data),"placement owner copy cannot mutate authoritative owner");
    build(); require(runtime.snapshot().observed == 1 && list.size == std::size(native_words), "unselected paused rebuild diagnostics pass through");
    select();watched_command_buffer=buffer.data();command_mapping_queries=0;build();
    require(list.size == std::size(native_words) + 16, "actual permanent producer hook inserts pose");
    require(consume() == 0x1234ABCD && last_mask == masks, "actual interpreter hook preserves selected native mask and return");
    require(command_mapping_queries==0,"native-owned command production/consumption never scans the process memory map");
    watched_command_buffer=nullptr;
    const auto old_epoch = runtime.snapshot().epoch;
    const auto unconsumed_old_epoch = buffer;
    runtime.release();
    require(!runtime.owner_snapshot().frozen && runtime.owner_snapshot().data==ptr(data),
            "release retains observed identity for separately revalidated placement work");
    require(!runtime.request(0, old_epoch), "stale UI epoch cannot reselect after resume");
    require(consume() == 0x1234ABCD && last_mask != masks &&
            std::all_of(last_mask, last_mask + 128, [](auto v) { return v == 0; }), "queued released commands use empty mask");
    runtime.synchronize(nullptr); require(runtime.snapshot().selected == -1, "pausing again does not reapply");
    select();
    buffer = unconsumed_old_epoch; // This queued list still has its original nonempty mask.
    consume(); require(last_mask != masks, "same pose in new epoch cannot revive queued old-session commands");
    select(); build();
    put(ptr(clock) + 0x80, 0.01f);
    consume(); require(last_mask != masks && runtime.snapshot().selected == -1, "consumer thaw permanently invalidates pose");
    put(ptr(clock) + 0x80, 0.0f); runtime.synchronize(nullptr); select();
    const auto actor_epoch = runtime.snapshot().epoch;
    require(runtime.request(0, actor_epoch), "queue old-actor request");
    put(base + 0x3EEBE88, std::uint32_t{18}); put(ptr(player) + 0xBC, std::uint32_t{18});
    runtime.synchronize(nullptr); require(runtime.snapshot().selected == -1 && !runtime.request(0, actor_epoch), "actor generation change rejects queued old-actor intent");
    select(); build();
    // The complete consumption barrier must include work AFTER the pose copy.
    block_interpret.store(true);
    auto job = std::async(std::launch::async, consume);
    await_consumer();
    auto releasing = std::async(std::launch::async, [&] { runtime.release(); });
    require(releasing.wait_for(std::chrono::milliseconds(30)) == std::future_status::timeout,
            "release waits through blend/skinning consumption boundary");
    continue_interpret.store(true);
    require(job.get() == 0x1234ABCD, "barrier preserves native return"); releasing.get();
    block_interpret.store(false);
    require(runtime.snapshot().selected == -1, "release completed after native consumer");
    runtime.synchronize(nullptr); select(); runtime.request_release(); runtime.synchronize(nullptr);
    require(runtime.snapshot().selected == -1, "UI release processed on native update");

    // Native animation capture uses the real hooked interpreter with its
    // deferred context and final named-output interval. No library pose is
    // selected, and neither game inputs nor output buffers may be changed.
    {
        alignas(16) std::array<std::uint8_t,0x80> native_context{},processing{};
        alignas(16) std::array<body_pose::JointParams,205> base_inputs{};
        alignas(16) std::array<body_pose::JointParams,38> finger_inputs{};
        alignas(16) std::array<body_pose::JointParams,651> cached_output{},skin_output{};
        std::copy_n(native_body::bind_joints.begin(),89,base_inputs.begin());
        constexpr auto finger_start=expression_pose::layout::segments[2].direct_start;
        std::copy_n(native_body::bind_joints.begin()+finger_start,38,finger_inputs.begin());
        base_inputs[2].values[8]+=.15f;
        pose_editor::scale(base_inputs[49],1.25f);
        for(auto &joint:base_inputs){joint.values[3]=NAN;joint.values[11]=1;}
        for(auto &joint:finger_inputs){joint.values[3]=NAN;joint.values[11]=1;}
        const auto before_base=base_inputs;
        const auto before_fingers=finger_inputs;
        put(ptr(hierarchy)+0x2C,std::uint32_t{0x100});
        put(ptr(hierarchy)+0x20,std::uint32_t{0x1000});
        std::memcpy(hierarchy.data()+0x1000,native_body::bind_joints.data(),sizeof(native_body::bind_joints));
        put(ptr(native_context),ptr(skeleton));put(ptr(native_context)+0x10,ptr(data)+0x1C0);
        put(ptr(processing)+8,ptr(native_context));put(ptr(processing)+0x28,ptr(hierarchy));
        expected_args[0]=native_context.data();capture_processing=processing.data();
        const auto evaluate_segment=[&](unsigned segment,bool wrong_lock=false)
        {
            const auto &group=expression_pose::layout::segments[segment];
            std::array<std::uint16_t,16> fields{};
            fields[0]=group.named_start;fields[8]=group.named_count;fields[9]=group.direct_count;
            put(ptr(hierarchy)+0x100+32*segment,fields);
            put(ptr(processing)+0x38,ptr(hierarchy)+0x100+32*segment);
            put(ptr(processing)+0x50,segment?ptr(finger_inputs):ptr(base_inputs));
            std::array<std::uint32_t,14> commands{0x00020010,0,0x000A001A,0,0,0,0,0,0,0,
                group.named_start,group.named_count,0x00020005,0};
            const auto named_offset=group.named_start*sizeof(body_pose::JointParams);
            put(ptr(commands)+4*4,ptr(cached_output)+named_offset);
            put(ptr(commands)+6*4,ptr(skin_output)+named_offset);
            put(ptr(commands)+8*4,ptr(data)+(wrong_lock?0x228:0x220));
            expected_segment=segment;
            require(interpret(commands.data(),commands.size(),native_context.data(),segment,
                expected_args[1],expected_args[2],expected_args[3])==0x1234ABCD,"native capture interpreter returns unchanged");
        };
        require(runtime.request_game_pose_capture(runtime.snapshot().epoch),"queue current cutscene pose without selecting a product");
        runtime.synchronize(nullptr);evaluate_segment(2);evaluate_segment(0);runtime.synchronize(nullptr);
        const auto captured=runtime.game_pose_capture();
        require(captured.state==native_body::CaptureState::complete&&captured.segments==5,
            "native consumer middleware captures body and fingers from one completed frame");
        for(std::size_t i=0;i<pose_editor::rig::owned_inputs.size();++i)
        {
            const auto input=pose_editor::rig::owned_inputs[i];
            auto expected=input<89?base_inputs[input]:finger_inputs[input-finger_start];
            expected.values[3]=native_body::bind_joints[input].values[3];
            expected.values[11]=native_body::bind_joints[input].values[11];
            require(!std::memcmp(&captured.joints[i],&expected,sizeof(expected)),"hook capture preserves every requested native joint");
        }
        require(captured.scales[0]==1.25f&&captured.scales[1]==1.0f,"capture keeps independent visible breast scale");
        require(captured_hierarchy_calls==2&&!std::memcmp(base_inputs.data(),before_base.data(),sizeof(base_inputs))&&
            !std::memcmp(finger_inputs.data(),before_fingers.data(),sizeof(finger_inputs)),
            "capture calls original once per group and leaves all native input bytes unchanged");
        require(runtime.request_game_pose_capture(runtime.snapshot().epoch),"queue invalid-output check");
        runtime.synchronize(nullptr);evaluate_segment(0,true);runtime.synchronize(nullptr);
        require(runtime.game_pose_capture().state==native_body::CaptureState::invalid_data,
            "foreign output lock cannot be saved as Chloe's cutscene pose");
        require(runtime.request_game_pose_capture(runtime.snapshot().epoch),"queue interrupted game capture");
        runtime.synchronize(nullptr);evaluate_segment(0);put(ptr(clock)+0x80,.01f);runtime.synchronize(nullptr);
        require(runtime.game_pose_capture().state==native_body::CaptureState::invalidated,
            "resuming during capture discards the partial cutscene pose");
        put(ptr(clock)+0x80,0.0f);capture_processing=nullptr;expected_args[0]=context.data();
        runtime.synchronize(nullptr);
    }

    alignas(16) std::array<body_pose::JointParams, 89> cache{}, bind{};
    cache_target = cache.data(); put(ptr(data) + 0x100, reinterpret_cast<std::uintptr_t>(cache.data()));
    put(ptr(hierarchy) + 0x20, std::uint32_t{0x400});
    for (std::size_t i = 0; i < 89; ++i)
    {
        cache[i].values[8] = -300.0f - i;
        bind[i].values[8] = 200.0f + i;
        native_input[i].values[8] = 100.0f + i;
    }
    cache[0]=bind[0]=native_input[0]=immutable_source[0];
    std::memcpy(hierarchy.data() + 0x400, bind.data(), sizeof(bind));
    std::array<std::uint8_t, 10> metadata{89,0,27,0,2,0,0,0,0,0};
    std::array<std::uint64_t, 2> validity{~std::uint64_t{0}, ~std::uint64_t{0}};
    std::size_t first_owned = 0, next_owned = 0;
    while (!body_pose::owns_base_joint(descriptor, first_owned)) ++first_owned;
    next_owned = first_owned + 1; while (!body_pose::owns_base_joint(descriptor, next_owned)) ++next_owned;
    validity[first_owned / 64] &= ~(std::uint64_t{1} << (63 - first_owned % 64));
    std::uintptr_t native_pointers[]{reinterpret_cast<std::uintptr_t>(native_input.data()), 0};
    std::array<std::uintptr_t, 6> pose_stack{0, reinterpret_cast<std::uintptr_t>(native_pointers), reinterpret_cast<std::uintptr_t>(validity.data()), 0,
                                          reinterpret_cast<std::uintptr_t>(metadata.data()), 0};
    native_pose_stack = pose_stack.data();
    expected_segment = 0; base_phase = 1; select(); build(); consume();
    require(cache[first_owned].values[8] == bind[first_owned].values[8], "invalid native slot0 baseline uses bind fallback");
    require(cache[next_owned].values[8] == native_input[next_owned].values[8] && cache[next_owned].values[8] != -300.0f - next_owned,
            "phase1 preserves current native slot0 rather than stale cache");
    require(cache[0].values[8] == 999 && rendered_input[next_owned].values[8] == joints[next_owned].values[8],
            "posed skinning input coexists with native unowned cache writes");
    const auto preserved = cache;
    context[0x10] = 2; base_phase = 2; build();
    const auto full_command = std::find(buffer.begin(), buffer.begin() + list.size, 0x0006000E);
    require(full_command != buffer.begin() + list.size, "phase2 full-copy marker");
    const auto full_offset = static_cast<std::size_t>(full_command - buffer.begin());
    std::uintptr_t original_source = 0; std::memcpy(&original_source, buffer.data() + full_offset + 2, 8);
    consume();
    require(cache[next_owned].values[8] == preserved[next_owned].values[8] && rendered_input[next_owned].values[8] == joints[next_owned].values[8],
            "phase2 renders selected pose without cached-pose feedback");
    std::uintptr_t restored_source = 0; std::memcpy(&restored_source, buffer.data() + full_offset + 2, 8);
    require(restored_source == original_source, "phase2 scratch pointer restored before returning");
    runtime.release(); consume();
    require(rendered_input[next_owned].values[8] == preserved[next_owned].values[8], "queued phase2 release renders pristine native baseline");
    require(runtime.snapshot().restored >= 2 && runtime.snapshot().cached_phase >= 1, "base cache diagnostics count completed work");

    // Exercise the real installed adapter, not just Workspace's math. Commands
    // remain immutable source references while the native evaluator and phase2
    // full-copy both consume the currently accepted private workspace.
    runtime.synchronize(nullptr); select();
    require(runtime.editor_snapshot().available, "valid V2 source and native object root expose editor handles");
    {
        const auto full=runtime.editor_snapshot();const auto status=runtime.editor_status();
        require(status.available==full.available&&status.dragging==full.dragging&&
            status.session==full.session&&status.revision==full.revision&&status.undo_depth==full.undo_depth&&
            status.edit_status==full.edit_status,"lightweight status retains guarded pose identity and edit result");
    }
    require(!runtime.set_editor_sources(source_ids, 1), "provenance cannot change after hook installation");
    auto expected_edit = immutable_source;
    pose_editor::Matrix expected_editor_root{};
    require(pose_editor::editor_root(object_root,immutable_source[0],cache[0],expected_editor_root), "native unowned root defines editor coordinates");
    auto assert_render = [&](const pose_editor::Joints &expected, const char *why)
    {
        for (std::size_t i = 0; i < rendered_input.size(); ++i)
            if (body_pose::owns_base_joint(descriptor, i))
                require(!std::memcmp(&rendered_input[i], &expected[i], sizeof(expected[i])), why);
        require(!std::memcmp(cache.data(), preserved.data(), sizeof(cache)), "editor leaves current native baseline cache byte-exact");
        require(!std::memcmp(joints, immutable_source.data(), sizeof(joints)), "compiled source joints remain byte-exact");
    };
    auto preview_edit = [&](pose_editor::Handle handle, pose_editor::Vec3 offset)
    {
        const auto state = runtime.editor_snapshot();
        const auto target = state.handles[static_cast<std::size_t>(handle)].world + offset;
        const auto drag = runtime.begin_editor_drag(handle, state.token());
        require(static_cast<bool>(drag), "current editor token starts a native runtime drag");
        const auto edit = runtime.update_editor_drag(drag, target);
        require(edit.accepted && !edit.clamped, "runtime accepts an in-reach preview");
        require(!state.use_joint_limits,"native editor starts without anatomical limits as requested");
        require(pose_editor::solve(expected_edit, handle, expected_editor_root, target,false).accepted, "independent expected unrestricted IK result");
        return drag;
    };
    context[0x10] = 1; base_phase = 1; build();
    const auto phase1_commands = buffer;
    const auto initial_editor_token = runtime.editor_snapshot().token();
    auto drag = preview_edit(pose_editor::Handle::left_hand, {0, .02f, 0});
    require(runtime.editor_snapshot().dragging, "live preview is marked as dragging");
    consume();
    require(last_joints != joints, "native Evaluate actually receives the private edited joint array");
    assert_render(expected_edit, "phase1 renders exact current hand IK");
    require(buffer == phase1_commands, "phase1 editor never rewrites queued heap commands");
    require(runtime.finish_editor_drag(drag, false), "mouse-up commits the rendered hand preview");
    require(!runtime.begin_editor_drag(pose_editor::Handle::left_hand, initial_editor_token), "stale revision cannot start another drag");
    require(!runtime.editor_snapshot().dragging && runtime.editor_snapshot().undo_depth == 1, "commit keeps one bounded undo entry");
    const auto hand_edit = expected_edit;

    context[0x10] = 2; base_phase = 2; build();
    const auto phase2_commands = buffer;
    drag = preview_edit(pose_editor::Handle::right_foot, {.01f, .01f, 0});
    consume(); assert_render(expected_edit, "phase2 full-copy renders current ankle IK and prior hand edit");
    require(buffer == phase2_commands, "phase2 temporary source restored before native interpreter returns");
    require(runtime.finish_editor_drag(drag, false), "second edit committed");
    const auto committed_edit = expected_edit;
    pose_editor::Record saved;
    require(runtime.export_editor(runtime.editor_snapshot().token(), "Fixture hand and ankle", true, saved), "native runtime exports full owned user record");
    require(saved.source.id == source_ids[0] && saved.custom, "saved record retains immutable base provenance");

    require(runtime.undo_editor(runtime.editor_snapshot().token()), "runtime undo accepted");
    consume(); assert_render(hand_edit, "phase2 undo reaches actual native rendered input");
    require(runtime.undo_editor(runtime.editor_snapshot().token(), true), "runtime reset restores original V2 source");
    consume(); assert_render(immutable_source, "phase2 reset restores exact compiled original");
    require(buffer == phase2_commands, "undo/reset leave existing commands intact");

    const auto finger_input=pose_editor::rig::finger_groups[1].inputs[1];
    require(runtime.set_editor_joint_limits(runtime.editor_snapshot().token(),false), "runtime limit opt-out accepted in frozen owner");
    const auto rotation_drag=runtime.begin_editor_rotation(runtime.editor_snapshot().token(),finger_input,2);
    require(static_cast<bool>(rotation_drag), "runtime slider transaction begins");
    require(runtime.update_editor_rotation(rotation_drag,125), "runtime accepts absolute finger slider preview");
    require(runtime.update_editor_rotation(rotation_drag,135), "second slider preview shares its transaction");
    const auto *finger_control=pose_editor::joint_rotation::control(finger_input);
    auto slider_expected=immutable_source;pose_editor::joint_rotation::Angles slider_angles{};
    require(pose_editor::joint_rotation::decode(*finger_control,pose_editor::rotation(slider_expected[finger_input]),slider_angles), "source finger channels decode");
    slider_angles[2]=135;
    pose_editor::rotation(slider_expected[finger_input],pose_editor::joint_rotation::to_native(*finger_control,slider_angles));
    consume();assert_render(slider_expected,"slider preview reaches actual interpreter and leaves other bones exact");
    const auto undo_before_slider=runtime.editor_snapshot().undo_depth;
    require(runtime.finish_editor_drag(rotation_drag,false),"slider deactivation commits");
    require(runtime.editor_snapshot().undo_depth==undo_before_slider+1,"many slider previews consume one undo entry");
    require(runtime.undo_editor(runtime.editor_snapshot().token()),"slider undo accepted");
    consume();assert_render(immutable_source,"slider undo restores exact original through interpreter");
    require(runtime.set_editor_joint_limits(runtime.editor_snapshot().token(),true),"runtime limit opt-in accepted");
    require(runtime.editor_snapshot().handles.size()==70,"runtime publishes joint, chest and leg-segment markers, retaining earlier IDs");
    for(const auto input:pose_editor::rig::supplemental_inputs)
    {
        const auto native_before=*cache_target;const auto breast_before=cache_target[input];
        require(runtime.rotate_editor_joint(runtime.editor_snapshot().token(),input,0,2),"independent breast rotation accepted");
        consume();
        body_pose::PoseDescriptor rendered{last_mask,last_joints,controls,body_pose::hierarchy_id,0};
        require(body_pose::owns_base_joint(rendered,input),"supplemental mask reaches actual native evaluator");
        require(!std::memcmp(&rendered_input[input],&last_joints[input],sizeof(body_pose::JointParams)),"rendered breast receives requested edit");
        require(!std::memcmp(&cache_target[input],&breast_before,sizeof(breast_before)),"breast edit does not accumulate in native animation cache");
        require(cache_target[0].values[8]==native_before.values[8],"breast edit preserves native root output");
        require(runtime.undo_editor(runtime.editor_snapshot().token()),"breast undo accepted");
        const auto scaling=runtime.begin_editor_scale(runtime.editor_snapshot().token(),input);
        require(static_cast<bool>(scaling),"native scale transaction accepted");
        require(runtime.update_editor_scale(scaling,25),"native scale preview accepted");
        require(runtime.finish_editor_drag(scaling,false),"native scale transaction finished");
        consume();
        require(rendered_input[input].values[0]==1.25f&&rendered_input[input].values[1]==1.25f&&rendered_input[input].values[2]==1.25f,
            "uniform scale reaches actual native evaluator");
        require(body_pose::owns_base_joint(rendered,input),"scale-only supplemental ownership reaches native evaluator");
        require(!std::memcmp(&cache_target[input],&breast_before,sizeof(breast_before)),"scale preserves native cache after rendering");
        require(runtime.undo_editor(runtime.editor_snapshot().token()),"native scale undo accepted");
        consume();require(last_mask==descriptor.valid_bits,"undo removes optional ownership from native evaluator");
    }

    require(!runtime.retained_scale().enabled,"playback scaling starts disabled");
    const auto retained_edit=runtime.begin_editor_scale(runtime.editor_snapshot().token(),49);
    require(bool(retained_edit)&&runtime.update_editor_scale(retained_edit,25),"retained scale source preview");
    require(!runtime.retain_editor_scale(true),"cannot capture a half-finished scale gesture");
    require(runtime.finish_editor_drag(retained_edit,false)&&runtime.retain_editor_scale(true),"capture completed pair for playback");
    require(runtime.retained_scale().factors==std::array<float,2>{1.25f,1},"capture original-relative left/right factors");
    const auto cancelled_scale=runtime.begin_editor_scale(runtime.editor_snapshot().token(),50);
    require(bool(cancelled_scale)&&runtime.update_editor_scale(cancelled_scale,40),"preview other side");
    require(runtime.retained_scale().factors[1]==1,"preview does not publish unfinished gameplay preference");
    require(runtime.finish_editor_drag(cancelled_scale,true),"cancel preview");
    require(runtime.retained_scale().factors[1]==1,"cancel retains prior playback scale");
    require(runtime.match_other_editor_scale(runtime.editor_snapshot().token(),49),"match publishes both sides");
    require(runtime.retained_scale().factors==std::array<float,2>{1.25f,1.25f},"matched factors preserved");
    require(runtime.undo_editor(runtime.editor_snapshot().token()),"undo match");
    require(runtime.retained_scale().factors==std::array<float,2>{1.25f,1},"scale undo updates playback pair");
    require(runtime.undo_editor(runtime.editor_snapshot().token(),true),"reset selected pose scales");
    require(runtime.retained_scale().factors==std::array<float,2>{1,1},"pose reset refreshes retained scales");
    require(runtime.retain_editor_scale(false)&&!runtime.retained_scale().enabled,"explicit clear releases playback ownership");
    consume();assert_render(immutable_source,"retained controls preserve the native source and reset pose");

    std::uint64_t receipt_serial=0;
    auto receipt_token=runtime.editor_snapshot().token();
    require(!runtime.request_user_pose(0,saved,runtime.snapshot().epoch,GetTickCount64()-1),"expired sender intent rejected at publication");
    auto stale_receipt_token=receipt_token;++stale_receipt_token.revision;
    require(!runtime.request_user_pose(0,saved,runtime.snapshot().epoch,0,nullptr,&stale_receipt_token),"sender cannot overwrite an intervening editor revision");
    require(runtime.request_user_pose(0,saved,runtime.snapshot().epoch,GetTickCount64()+10000,&receipt_serial,&receipt_token),"bounded sender intent queued");
    require(!runtime.request_user_pose(0,saved,runtime.snapshot().epoch,0,nullptr,&receipt_token),"second sender cannot replace queued work");
    runtime.cancel_user_pose(receipt_serial+1);
    require(runtime.user_pose_state()==body_pose::Runtime::UserPoseState::queued,"foreign receipt cannot cancel intent");
    runtime.cancel_user_pose(receipt_serial);
    runtime.synchronize(nullptr);build();consume();
    assert_render(immutable_source,"cancelled sender intent cannot apply later");
    const auto lease_deadline=GetTickCount64()+5;
    require(runtime.request_user_pose(0,saved,runtime.snapshot().epoch,lease_deadline,&receipt_serial),"short sender lease queued");
    // Sleep(10) can return inside one coarse GetTickCount64 tick. Wait for the
    // actual deadline used by the receiver, including on a faster test run.
    while(GetTickCount64()<=lease_deadline)Sleep(1);
    runtime.synchronize(nullptr);build();consume();
    require(runtime.user_pose_state()==body_pose::Runtime::UserPoseState::rejected,"lease expires at native boundary");
    assert_render(immutable_source,"expired sender intent preserves previous pose");
    require(runtime.request_user_pose(0,saved,runtime.snapshot().epoch,0,&receipt_serial),"cancel-release fixture queued");
    runtime.request_release();runtime.cancel_user_pose(receipt_serial);runtime.synchronize(nullptr);
    require(runtime.snapshot().selected==-1,"cancelling sender preserves newer Space release");
    select();build();consume();
    require(runtime.request_user_pose(0, saved, runtime.snapshot().epoch), "custom record queues with base selection");
    require(runtime.user_pose_state() == body_pose::Runtime::UserPoseState::queued, "saved pose not reported applied before native validation");
    require(runtime.user_pose_receipt().segments==0,"queue alone does not acknowledge native consumption");
    runtime.synchronize(nullptr);
    require(runtime.user_pose_receipt().segments==0,"import alone does not acknowledge native consumption");
    build(); consume();
    require(runtime.user_pose_state() == body_pose::Runtime::UserPoseState::applied, "validated custom record reports applied");
    require((runtime.user_pose_receipt().segments&1)==1,"receipt records completed native body interpreter");
    require(runtime.user_pose_receipt().revision==runtime.editor_snapshot().revision,"receipt identifies imported editor revision");
    assert_render(committed_edit, "saved user record import reaches frozen native rendering");
    expected_segment=2;context[0x10]=1;base_phase=0;build();consume();
    require((runtime.user_pose_receipt().segments&5)==5,"history fixture consumes body and fingers at one revision");
    expected_segment=0;context[0x10]=2;base_phase=2;
    require(runtime.editor_snapshot().modified, "imported override displayed as modified");
    auto bad_record = saved;
    bad_record.source.id = "wrong-original";
    require(!runtime.request_user_pose(0, bad_record, runtime.snapshot().epoch), "wrong base ID rejected before queue");
    bad_record = saved; bad_record.source.joint_sha256[0] ^= 1;
    require(runtime.request_user_pose(0, bad_record, runtime.snapshot().epoch), "matching ID may queue for full native-thread hash validation");
    runtime.synchronize(nullptr); build(); consume();
    assert_render(immutable_source, "incompatible saved source hash cannot modify native input");
    require(!runtime.editor_snapshot().modified, "rejected saved hash exposes original pose state");
    require(runtime.user_pose_state() == body_pose::Runtime::UserPoseState::rejected, "rejected saved hash cannot be reported as loaded");
    bad_record = saved; bad_record.owned[0].values[8] += 1;
    require(runtime.request_user_pose(0, bad_record, runtime.snapshot().epoch), "tampered owned record queues for scope validation");
    runtime.synchronize(nullptr); build(); consume();
    assert_render(immutable_source, "saved record cannot change protected bone translation");
    require(runtime.request_user_pose(0, saved, runtime.snapshot().epoch), "valid saved intent queued");
    require(runtime.request(0, runtime.snapshot().epoch), "later original selection replaces saved intent atomically");
    runtime.synchronize(nullptr); build(); consume();
    assert_render(immutable_source, "replaced user intent cannot leak onto an original selection");

    if(argc==2&&!chapter2)
    {
        std::ifstream file(argv[1],std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(file)),{});
        std::vector<pose_editor::StoredPose> converted;std::uint64_t next=0;
        require(pose_editor::storage_detail::decode(bytes,converted,next)&&converted.size()==1,"actual bridge output parses in production store");
        runtime.request_release();runtime.synchronize(nullptr);
        const auto bridge_before=bridge_backend.state();std::uint64_t bridge_serial=0;
        runtime.synchronize(nullptr);
        require(bridge_backend.queue(converted[0].record,bridge_before,GetTickCount64()+10000,bridge_serial),"actual G9 converter record queued from idle backend");
        runtime.synchronize(nullptr);build();consume();
        require(runtime.user_pose_state()==body_pose::Runtime::UserPoseState::applied,"actual G9 record passes native import validation");
        require(bridge_backend.receipt(bridge_serial,bridge_before)==pose_library_bridge::Receipt::waiting,"backend cannot acknowledge before fingers consume");
        for(std::size_t i=0;i<pose_editor::rig::owned_inputs.size();++i)
            require(!std::memcmp(&last_joints[pose_editor::rig::owned_inputs[i]],&converted[0].record.owned[i],sizeof(body_pose::JointParams)),
                "all seventy converted body/finger records reach the native descriptor unchanged");
        expected_segment=2;context[0x10]=1;base_phase=0;build();consume();
        require((runtime.user_pose_receipt().segments&5)==5,"bridge acknowledgment waits for both native body and finger consumers");
        require(bridge_backend.receipt(bridge_serial,bridge_before)==pose_library_bridge::Receipt::applied,"backend confirms actual complete native application");
        expected_segment=0;context[0x10]=2;base_phase=2;select();build();consume();
        assert_render(immutable_source,"bridge application and release preserve original source cache");
    }

    pose_editor::Record captured_record{};
    require(pose_editor::make_source_key(native_body::source_id,native_body::source,captured_record.source),
        "native capture source fingerprints the original complete bind rig");
    captured_record.custom=true;captured_record.name="Saved cutscene fixture";
    auto captured_pose=native_body::bind_joints;
    captured_pose[2].values[8]+=.15f;
    for(std::size_t i=0;i<pose_editor::rig::owned_inputs.size();++i)
        captured_record.owned[i]=captured_pose[pose_editor::rig::owned_inputs[i]];
    for(unsigned side=0;side<2;++side)
    {
        const auto input=pose_editor::rig::supplemental_inputs[side];
        captured_record.supplemental[side]=pose_editor::rotation(captured_pose[input]);
        captured_record.supplemental_scale[side]=side?1.0f:1.25f;
        pose_editor::scale(captured_pose[input],*captured_record.supplemental_scale[side]);
    }
    require(runtime.request_user_pose(native_body::pose_index,captured_record,runtime.snapshot().epoch),
        "saved cutscene uses its own native source without a vendor pose");
    runtime.synchronize(nullptr);build();consume();
    require(runtime.snapshot().selected==native_body::pose_index&&runtime.user_pose_state()==body_pose::Runtime::UserPoseState::applied,
        "captured pose reaches normal game selection and validated import");
    require(runtime.editor_snapshot().available&&!runtime.editor_snapshot().modified,
        "native capture begins as a clean editable starting pose");
    assert_render(captured_pose,"native capture translation and joint pose reach actual skinning inputs");
    require(rendered_input[49].values[0]==1.25f,"saved capture size reaches the actual native evaluator");
    const auto native_scale=runtime.begin_editor_scale(runtime.editor_snapshot().token(),49);
    require(bool(native_scale)&&runtime.update_editor_scale(native_scale,40)&&runtime.finish_editor_drag(native_scale,false),
        "saved cutscene supports the existing scale transaction");
    require(runtime.undo_editor(runtime.editor_snapshot().token(),true),"reset saved cutscene to its captured starting pose");
    consume();require(rendered_input[49].values[0]==1.25f,"reset does not replace captured scale with bind scale");
    auto invalid_capture=captured_record;invalid_capture.source.joint_sha256[0]^=1;
    require(runtime.request_user_pose(native_body::pose_index,invalid_capture,runtime.snapshot().epoch),"queue corrupt native source identity");
    runtime.synchronize(nullptr);build();consume();
    require(runtime.snapshot().selected<0&&!runtime.editor_snapshot().available&&runtime.user_pose_state()==body_pose::Runtime::UserPoseState::rejected,
        "invalid native capture releases safely instead of applying a bind T-pose");
    select();build();consume();assert_render(immutable_source,"ordinary imported pose still works after native capture and rejection");

    require(runtime.apply_hand_pose(runtime.editor_status().token(),hand_poses::Side::left,4),"apply left gesture through runtime");
    require(runtime.set_hand_pose_lock(runtime.editor_status().token(),0,true),"lock exact left finger shape");
    build();consume();
    pose_editor::Joints locked_native{};std::memcpy(locked_native.data(),last_joints,sizeof(locked_native));
    pose_editor::HandPoseLocks retained;retained.capture(0,locked_native);
    require(runtime.request_user_pose(native_body::pose_index,captured_record,runtime.snapshot().epoch),"queue changed body with locked left hand");
    runtime.synchronize(nullptr);build();consume();
    auto expected_locked=captured_pose;retained.apply(expected_locked);
    require(!std::memcmp(last_joints,expected_locked.data(),sizeof(expected_locked)),
        "native publication changes body and wrist but keeps only locked local fingers exact");
    require(runtime.editor_status().hand_locked[0]&&!runtime.editor_status().hand_locked[1],"lock survives body source change");
    require(runtime.user_pose_receipt().revision==runtime.editor_status().revision,"saved pose receipt includes retained shape revision");
    runtime.request_release();runtime.synchronize(nullptr);select();build();consume();
    require(!runtime.editor_status().hand_locked[0],"releasing frozen pose clears hand lock");
    assert_render(immutable_source,"released hand lock cannot leak into a later frozen pose");

    const auto before_thaw = runtime.editor_snapshot();
    put(ptr(clock) + 0x80, .01f);
    require(!runtime.begin_editor_drag(pose_editor::Handle::left_hand, before_thaw.token()), "UI editor checks actual native thaw before next Photo update");
    require(runtime.snapshot().selected == -1, "transient thaw permanently clears editor selection");
    put(ptr(clock) + 0x80, 0.0f);
    runtime.synchronize(nullptr); select();
    const auto before_root_change = runtime.editor_snapshot();
    auto moved_root = object_root; moved_root.values[12] = 10;
    put(ptr(data) + 0x1C0, moved_root); runtime.synchronize(nullptr);
    require(std::abs(runtime.editor_snapshot().handles[0].world.x - before_root_change.handles[0].world.x - 10) < .00001f,
            "editor handle positions follow actual FgData object-root matrix");
    require(!runtime.begin_editor_drag(pose_editor::Handle::left_hand, before_root_change.token()), "root change invalidates previous camera-plane command token");
    put(ptr(data) + 0x1C0, object_root); runtime.synchronize(nullptr);

    // Release cannot reset/reuse a mutable descriptor while native blend or
    // skinning still consumes it. Saved intent and all old edit tokens die at
    // that same boundary, even if the UI immediately asks for them again.
    require(runtime.request_user_pose(0, saved, runtime.snapshot().epoch), "select saved edit for lifetime barrier");
    runtime.synchronize(nullptr); build();
    const auto edited_session = runtime.editor_snapshot();
    entered_interpret.store(false); continue_interpret.store(false); block_interpret.store(true);
    job = std::async(std::launch::async, consume);
    await_consumer();
    require(last_joints != joints, "barrier holds a private editor allocation");
    for (std::size_t i = 0; i < rendered_input.size(); ++i)
        if (body_pose::owns_base_joint(descriptor, i))
            require(!std::memcmp(&rendered_input[i], &committed_edit[i], sizeof(committed_edit[i])),
                    "in-flight native consumer has committed edited data");
    releasing = std::async(std::launch::async, [&] { runtime.release(); });
    require(releasing.wait_for(std::chrono::milliseconds(30)) == std::future_status::timeout,
            "release waits before invalidating live mutable editor storage");
    require(!std::memcmp(last_joints, committed_edit.data(), sizeof(committed_edit)), "private allocation remains intact until native consumer completes");
    continue_interpret.store(true); require(job.get() == 0x1234ABCD, "edited consumer completes once"); releasing.get();
    block_interpret.store(false);
    assert_render(committed_edit, "finished edited consumer restores native cache before release completes");
    require(!runtime.editor_snapshot().available, "completed release removes editor handles");
    require(runtime.user_pose_state() == body_pose::Runtime::UserPoseState::none, "release clears pending saved pose acknowledgement");
    require(!runtime.request_user_pose(0, saved, edited_session.session.epoch), "saved record cannot revive a released session");
    require(!runtime.begin_editor_drag(pose_editor::Handle::left_hand, edited_session.token()), "released UI token cannot change a new workspace");
    require(!runtime.update_editor_drag(drag, {0,0,0}).accepted, "released drag cannot edit storage");
    consume();
    require(rendered_input[next_owned].values[8] == preserved[next_owned].values[8], "queued edited phase2 command releases to pristine native input");
    require(!std::memcmp(joints, immutable_source.data(), sizeof(joints)) && !std::memcmp(controls, v2.controls, sizeof(controls)),
            "original compiled poses and controls untouched after all editor paths");
    std::puts("Body pose passed: command transactions, three exact-prologue hooks and native ABIs, session/thaw/actor guards, fresh slot0/bind cache, real V2 phase1/phase2 IK consumption, immutable commands/source/cache, saved-record validation, root transforms, undo/reset and complete edited-consumer release barrier.");
    diagnostic_history::recorder.drain();diagnostic_history::recorder.drain();
    std::ifstream history_file(diagnostic_history::recorder.path());
    const std::string history{std::istreambuf_iterator<char>(history_file),{}};
    for(const char *event:{"pose_selection_accepted","pose_applied","pose_segment_applied","pose_edit_committed","pose_released"})
        require(history.find(diagnostic_history::quote(event))!=std::string::npos,"Production runtime emitted the complete pose lifecycle");
    require(history.find("UNCHARTED_USER_POSES")!=std::string::npos,"History contains the lossless pose record");
    require(history.find("\"action\":\"undo\"")!=std::string::npos&&history.find("\"action\":\"reset\"")!=std::string::npos,
        "History preserves reset and undo event identity");
    require(history.find("history_gap")==std::string::npos,"Runtime fixture history has no missing events");
    std::puts("Production pose history passed: selection, consumed segments, committed edits, reset, undo and release.");
    return 0;
}
