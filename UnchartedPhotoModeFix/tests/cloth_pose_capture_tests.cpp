#include "../src/cloth_pose_runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

static void require(bool condition, const char *message)
{
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
template<class T> static void put(void *buffer, std::size_t offset, T value)
{
    std::memcpy(static_cast<std::uint8_t *>(buffer)+offset, &value, sizeof(value));
}

int main()
{
    cloth_pose::Runtime runtime;
    require(runtime.initialize(), "one observer initialized");
    alignas(16) std::array<std::uint8_t, 0x200> data{}, hierarchy{};
    alignas(16) std::array<std::uint8_t, 0x40> context{};
    alignas(16) std::array<std::uint8_t, 0x100> processing{};
    std::array<cloth_pose::SolvedJoint, 206> world{};
    for (std::size_t i=0; i<world.size(); ++i)
        for (std::size_t j=0; j<16; ++j) world[i].values[j]=static_cast<float>(i*16+j);
    const auto address=[](auto &value) { return reinterpret_cast<std::uintptr_t>(value.data()); };
    cloth_pose::Owner owner{0x10010, address(data), address(hierarchy), 3};
    put(context.data(), 0x10, address(data)+0x1C0);
    put(context.data(), 0x18, std::uintptr_t{0xBAD0BAD0});
    put(processing.data(), 8, address(context));
    put(processing.data(), 0x28, address(hierarchy));
    put(processing.data(), 0x30, std::uintptr_t{0xBAD0BAD0});
    put(processing.data(), 0x38, address(hierarchy)+64);
    put(processing.data(), 0x58, address(world));
    put(hierarchy.data(), 64, std::uint16_t{0});
    put(hierarchy.data(), 64+16, std::uint16_t{205});
    runtime.synchronize(true, owner, 7, 0,nullptr);
    runtime.observe_hierarchy(nullptr, processing.data());
    auto capture=runtime.snapshot();
    require(capture.active && capture.captured==1 && capture.segment_mask==1, "accepted native base segment");
    require(!std::memcmp(&capture.root, &world[1], 64), "skip identity sentinel and copy exact root bytes");
    require(!std::memcmp(&capture.head, &world[45], 64), "copy exact named headb output");
    require(capture.rejected==0, "unrelated workbuffer pointers ignored");
    const auto original=capture.root;
    world[1].values[0]=std::numeric_limits<float>::quiet_NaN();
    runtime.observe_hierarchy(nullptr, processing.data());
    capture=runtime.snapshot();
    require(capture.rejected==1 && capture.captured==1, "non-finite output rejected transactionally");
    require(!std::memcmp(&capture.root, &original, 64), "failed capture cannot partially overwrite prior output");
    put(processing.data(), 0x28, address(hierarchy)+8);
    put(processing.data(), 0x08, std::uintptr_t{1});
    runtime.observe_hierarchy(nullptr, processing.data());
    require(runtime.snapshot().rejected==1, "foreign hierarchy rejected before invalid backpointer read");
    put(processing.data(), 0x28, address(hierarchy));
    put(processing.data(), 0x08, address(context));
    runtime.synchronize(true, owner, 7, 1,nullptr);
    capture=runtime.snapshot();
    require(capture.segment_mask==0 && capture.root.values[0]==0 && capture.head.values[0]==0,
            "pose changes invalidate captured transforms without exposing stale values");
    world[1].values[0]=0;
    put(hierarchy.data(), 64+16, std::uint16_t{206});
    runtime.observe_hierarchy(nullptr, processing.data());
    require(runtime.snapshot().rejected==2, "unknown segment bounds rejected");
    put(hierarchy.data(), 64+16, std::uint16_t{205});
    runtime.observe_hierarchy(nullptr, processing.data());
    require(runtime.snapshot().segment_mask==1,"valid capture restored before ineligible transition");
    runtime.synchronize(false,owner,8,-1,nullptr);
    capture=runtime.snapshot();
    require(!capture.active&&!capture.segment_mask&&capture.root.values[0]==0,
            "ineligible transition invalidates the previous custom capture");
    for(unsigned i=0;i<32;++i)
    {
        runtime.synchronize(false,owner,9+i,-1,nullptr);
        runtime.synchronize_edit(0,false,nullptr);
        runtime.observe_hierarchy(nullptr,reinterpret_cast<void *>(1));
    }
    capture=runtime.snapshot();
    require(capture.epoch==40&&!capture.active&&!capture.segment_mask&&capture.rejected==2,
            "repeated inactive updates retain current epoch and bypass native context");
    runtime.synchronize(true,owner,42,1,nullptr);
    require(!runtime.snapshot().segment_mask,"reactivation cannot expose an old capture");
    runtime.observe_hierarchy(nullptr,processing.data());
    require(runtime.snapshot().segment_mask==1,"reactivation accepts a fresh capture");
    // Visibility reads only a verified, complete, revision-matched solve.
    pose_editor::surface::Frame surface{};
    runtime.synchronize_edit(123,false,nullptr);
    require(!runtime.surface_frame(42,1,123,surface),"incomplete surface cannot leak old bones");
    runtime.invoke_body_consumer(owner.data,42,1,[&](){
        runtime.mark_body_applied();runtime.observe_hierarchy(nullptr,processing.data());return 0;});
    for(const auto range:std::array<std::array<std::uint16_t,2>,3>{{{205,62},{267,38},{626,25}}})
    {
        put(hierarchy.data(),64,range[0]);put(hierarchy.data(),64+16,range[1]);
        runtime.observe_hierarchy(nullptr,processing.data());
    }
    require(runtime.surface_frame(42,1,123,surface),"read-only full body surface publication");
    require(surface.present[0]&&surface.present[304]&&surface.present[650]&&!surface.present[305],"omitted face LOD stays absent");
    require(!std::memcmp(surface.solved[0].data(),world[1].values,64),"exact native row/scale bytes retained");
    require(!runtime.surface_frame(41,1,123,surface)&&!runtime.surface_frame(42,0,123,surface)&&
        !runtime.surface_frame(42,1,124,surface),"foreign pose epoch and editor revision rejected");
    runtime.synchronize_edit(124,false,nullptr);
    require(!runtime.surface_frame(42,1,124,surface),"new edit immediately invalidates old surface");
    runtime.release();
    put(processing.data(), 0x08, std::uintptr_t{1});
    runtime.observe_hierarchy(nullptr, processing.data());
    require(!runtime.snapshot().active && runtime.snapshot().segment_mask==0, "release stops observation before touching native context");
    std::puts("Cloth capture: native backpointer, identity sentinel, exact outputs, finite/bounds guards, foreign fast path, pose invalidation and release passed; no physics invoked.");
}
