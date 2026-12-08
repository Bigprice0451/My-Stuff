#include "native_cloth_seek_fixture.hpp"

using namespace native_cloth_test;

int main()
{
    auto f=std::make_unique<Fixture>();auto r=std::make_unique<cloth_pose::Runtime>();
    require(r->initialize(f->base),"isolated runtime registered");cloth_pose::NativeSeekTestAccess::install(*r);
    auto read=[](std::uintptr_t at,auto &v){return native_photo::read(at,v);};
    cloth_pose::NativeInventory inventory{};
    require(cloth_pose::read_native_inventory(f->base,f->owner,read,inventory)&&inventory.mask==7,"complete occupied pool includes all three owned children and excludes foreign parent");
    put(f->base+0x66CE200,std::uint64_t{2});put(f->base+0x66CE400,std::uint64_t{29});
    require(cloth_pose::read_native_inventory(f->base,f->owner,read,inventory)&&inventory.mask==7,"new and initialized allocation sets both included");
    put(ptr(f->actors[1]),f->base+0x2BAF790);
    require(!cloth_pose::read_native_inventory(f->base,f->owner,read,inventory),"changed native cloth vtable cannot silently remove an owned child");
    put(ptr(f->actors[1]),f->base+0x2BAF780);
    put(ptr(f->hierarchy[2])+4,std::uint32_t{123});
    require(!cloth_pose::read_native_inventory(f->base,f->owner,read,inventory),"unsupported owned rig fails entire inventory");
    put(ptr(f->hierarchy[2])+4,cloth_pose::mapping::rigs[1].identity);
    put(ptr(f->hierarchy[2])+4,cloth_pose::mapping::rigs[0].identity);put(ptr(f->hierarchy[2])+0x10,std::uint16_t{109});put(ptr(f->hierarchy[2])+0x12,std::uint16_t{109});
    require(!cloth_pose::read_native_inventory(f->base,f->owner,read,inventory),"duplicate rig cannot overwrite an expected child");
    put(ptr(f->hierarchy[2])+4,cloth_pose::mapping::rigs[1].identity);put(ptr(f->hierarchy[2])+0x10,std::uint16_t{104});put(ptr(f->hierarchy[2])+0x12,std::uint16_t{104});
    put(f->base+0x66CE600,std::uint64_t{2});
    require(!cloth_pose::read_native_inventory(f->base,f->owner,read,inventory),"retiring owned slot rejected");put(f->base+0x66CE600,std::uint64_t{0});
    void *client=reinterpret_cast<void *>(0x98765);constexpr std::uint64_t epoch=0x100000007ULL,serial=0x200000009ULL;
    put(ptr(f->pool)+0x380+0x100,std::uintptr_t{0});
    require(!r->arm_native_seek(f->owner,client,epoch,serial,nullptr),"missing child cache rejects before native dispatch");
    put(ptr(f->pool)+0x380+0x100,ptr(f->child_cache[0]));
    f->child_cache[0][4].values[0]=std::numeric_limits<float>::quiet_NaN();
    require(!r->arm_native_seek(f->owner,client,epoch,serial,nullptr),"nonfinite child baseline rejects before native dispatch");
    f->child_cache[0][4]=joint();
    // Real evaluated hair/necklace records carry NaN bits in the two unused
    // W lanes. They must survive a refresh without being interpreted as XYZ.
    const std::uint32_t padding=0xFFFFFFFF;
    for(unsigned i=0;i<3;++i)
        for(unsigned j=0;j<cloth_pose::mapping::rigs[i].count;++j)
        {
            std::memcpy(&f->child_cache[i][j].values[3],&padding,4);
            std::memcpy(&f->child_cache[i][j].values[11],&padding,4);
        }
    std::memcpy(&f->cache[44].values[3],&padding,4);
    std::memcpy(&f->cache[44].values[11],&padding,4);
    require(r->arm_native_seek(f->owner,client,epoch,serial,nullptr),"validated native seek armed without selecting a custom pose");
    f->cache[44].values[8]=10;
    require(!r->finish_native_seek(epoch,serial),"native cohort completion alone cannot invent parent outputs");
    NativeCall parent;parent.prepare(*f,0,0,205);
    cloth_pose::Runtime::observe_hierarchy(nullptr,parent.processing.data());
    require(!r->finish_native_seek(epoch,serial),"ordinary frozen capture lacks selected cohort provenance");
    native_character_refresh::CohortObservation observation{{ptr(f->indirect[0]),f->owner.player,0,f->owner.data,10},client,epoch,serial,2};
    auto capture=[&](){if(parent.segment[0]==0)parent.outputs[45].values[3]=20;cloth_pose::Runtime::observe_hierarchy(nullptr,parent.processing.data());};
    auto stale=observation;stale.serial=9;
    native_character_refresh::RuntimeTestAccess::observe(stale,capture);
    require(!r->finish_native_seek(epoch,serial),"truncated or stale cohort tag rejected");
    constexpr std::array<std::uint16_t,8> starts{0,205,267,305,377,460,567,626},counts{205,62,38,72,83,107,59,25};
    for(unsigned i:std::array<unsigned,5>{0,1,2,3,7})
    {parent.prepare(*f,0,starts[i],counts[i]);native_character_refresh::RuntimeTestAccess::observe(observation,capture);}
    require(r->finish_native_seek(epoch,serial),"matching completed native cohort seals actual parent segments");
    r->synchronize(true,f->owner,17,-1,nullptr);r->synchronize_edit(0,false,nullptr);
    require(r->native_seek_status().decoded,"ordinary unselected Photo synchronization preserves native seek");
    for(unsigned i=0;i<3;++i)
    {
        NativeCall child;const auto &rig=cloth_pose::mapping::rigs[i];child.prepare(*f,i+1,0,rig.count);
        child.inputs=f->child_cache[i];
        for(unsigned j=0;j<rig.followers;++j)if(rig.parent[j]==43||rig.parent[j]==44)child.inputs[j].values[8]=20;
        const auto before=child.inputs;const auto source=ptr(child.inputs);
        require(cloth_pose::Runtime::invoke_hierarchy(reinterpret_cast<void *>(123),child.processing.data(),&NativeCall::evaluate)==reinterpret_cast<void *>(123),"native child original returns exactly once");
        std::uintptr_t restored=0;std::memcpy(&restored,child.processing.data()+0x50,8);
        require(restored==source,"native child scratch pointer restored");
        require(child.outputs[1].values[3]==10,"all three native child roots visibly follow captured native parent movement");
        require(!std::memcmp(before.data(),child.inputs.data(),rig.followers*sizeof(before[0])),"native follower input cache remains exact");
        require(child.inputs[rig.count-1].values[8]==77,"native simulated-tail writes preserved");
        unsigned missing_face=0;
        for(unsigned j=0;j<rig.followers;++j)if(rig.face[j]&&rig.parent[j]>=377&&rig.parent[j]<626)
        {
            ++missing_face;
            require(std::abs(child.outputs[j+1].values[3]-15)<0.0001f,"missing face LOD uses paired pre-seek anchors despite changed native heada/headb");
        }
        require(missing_face!=0,"each supported rig exercises a missing face-LOD follower");
        require(r->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::pending,"child outputs cannot acknowledge missing solver reset");
        cloth_pose::NativeSeekTestAccess::acknowledge(*r,i);
    }
    auto status=r->native_seek_status();
    require(status.state==cloth_pose::Runtime::NativeSeekState::ready&&status.captured_children==7&&status.reset_children==7,"all exact child captures and resets required for readiness");
    require(status.parent_segments==0x8F,"actual coarse native face LOD uses proven follower offsets without inventing missing captures");
    require(r->finish_native_seek(epoch,serial),"completion sealing is idempotent after ready");
    require(!r->finish_native_seek(epoch,serial+1),"other transaction cannot seal current seek");
    cloth_pose::NativeSeekTestAccess::fail_collider(*r,0);
    require(r->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::failed,"later loss of required collider validity invalidates ready state");
    r->cancel_native_seek();require(r->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::idle,"cancel removes native seek and waits callbacks");
    require(cloth_pose::NativeSeekTestAccess::capture_invalidated(*r),"metadata reset invalidates every retained matrix without a large temporary");
    for(unsigned i=0;i<3;++i)f->child_cache[i][cloth_pose::mapping::rigs[i].count-1].values[8]=13;
    require(r->arm_native_seek(f->owner,client,epoch,serial+1,nullptr),"next seek armed independently");
    require(!r->finish_native_seek(epoch,serial+1),"new request cannot reuse prior transaction matrix presence");
    observation.serial=serial+1;
    for(unsigned i:std::array<unsigned,5>{0,1,2,3,7})
    {parent.prepare(*f,0,starts[i],counts[i]);native_character_refresh::RuntimeTestAccess::observe(observation,capture);}
    require(r->finish_native_seek(epoch,serial+1),"second exact cohort completes before attachment wait");
    for(unsigned i=0;i<3;++i)
    {
        NativeCall child;child.prepare(*f,i+1,0,cloth_pose::mapping::rigs[i].count);
        cloth_pose::Runtime::invoke_hierarchy(nullptr,child.processing.data(),&NativeCall::evaluate);
        const auto &rig=cloth_pose::mapping::rigs[i];
        for(unsigned j=0;j<rig.followers;++j)if(rig.face[j]&&rig.parent[j]>=377&&rig.parent[j]<626)
            require(std::abs(child.outputs[j+1].values[3]-15)<0.0001f,"repeated seek keeps original headb pairing for unchanged native followers despite sim-tail changes");
        cloth_pose::NativeSeekTestAccess::acknowledge(*r,i);
    }
    put(f->base+0x66CE400,std::uint64_t{61});
    require(r->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::failed,"new same-parent cloth between decode and first-reset acknowledgment fails complete inventory");
    put(f->base+0x66CE400,std::uint64_t{29});
    require(r->arm_native_seek(f->owner,client,epoch,serial+2,nullptr),"post-failure new transaction revalidates complete inventory");
    cloth_pose::NativeSeekTestAccess::timeout(*r);
    require(r->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::failed,"missing parent or child acknowledgement times out closed");
    r->release();require(!r->snapshot().active,"release retains no custom pose selection");
    for(unsigned i=0;i<3;++i)
    {
        const auto &rig=cloth_pose::mapping::rigs[i];
        for(unsigned j=0;j<rig.followers;++j)
        {
            if(rig.parent[j]==43)f->child_cache[i][j].values[8]=4;
            if(rig.parent[j]==44)f->child_cache[i][j].values[8]=14;
        }
    }
    require(r->arm_native_seek(f->owner,client,epoch,serial+3,nullptr),"changed native rigid cache establishes a new paired baseline");
    observation.serial=serial+3;
    for(unsigned i:std::array<unsigned,5>{0,1,2,3,7})
    {parent.prepare(*f,0,starts[i],counts[i]);native_character_refresh::RuntimeTestAccess::observe(observation,capture);}
    require(r->finish_native_seek(epoch,serial+3),"changed-baseline cohort seals independently");
    for(unsigned i=0;i<3;++i)
    {
        NativeCall child;const auto &rig=cloth_pose::mapping::rigs[i];child.prepare(*f,i+1,0,rig.count);
        cloth_pose::Runtime::invoke_hierarchy(nullptr,child.processing.data(),&NativeCall::evaluate);
        for(unsigned j=0;j<rig.followers;++j)if(rig.face[j]&&rig.parent[j]>=377&&rig.parent[j]<626)
            require(std::abs(child.outputs[j+1].values[3]-1)<0.0001f,"changed rigid anchors refresh pairing instead of retaining a stale headb");
    }
    r->cancel_native_seek();
    // Character movement reuses native settling without releasing a selected
    // product/editor pose, and cannot cancel another client's native seek.
    require(r->prepare_character_move(f->owner,client,epoch,serial+4,nullptr),"unselected game pose arms native attachment refresh");
    r->cancel_native_seek(reinterpret_cast<void *>(0x12345));
    require(r->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::pending,"unrelated client cannot cancel an attachment transaction");
    r->cancel_native_seek(client);
    require(r->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::idle,"own cancelled character move removes its pending capture");
    r->synchronize(true,f->owner,17,41,nullptr);r->synchronize_edit(55,false,nullptr);
    require(r->prepare_character_move(f->owner,client,17,serial+5,nullptr),"custom-pose movement resets settling without native seek ownership");
    require(r->snapshot().active&&r->snapshot().pose==41&&r->snapshot().epoch==17,"selected body/editor pose remains owned after movement");
    auto stale_owner=f->owner;stale_owner.generation++;
    require(!r->prepare_character_move(stale_owner,client,17,serial+6,nullptr),"recycled movement owner cannot reset a live custom pose");
    require(r->snapshot().pose==41,"rejected movement preserves selected pose");
    r->release();
    // Equip a fourth owned rig, then remove it again. Exercise the same
    // transaction that Position uses and require every equipped child to settle.
    const auto &bracelet = cloth_pose::mapping::rigs[3];
    std::array<body_pose::JointParams, 11> wrist_cache{};
    wrist_cache.fill(joint());
    put(ptr(f->actors[4])+0x4E0, ptr(f->indirect[0]));
    put(ptr(f->actors[4])+0x4E8, f->owner.generation);
    put(ptr(f->hierarchy[4])+4, bracelet.identity);
    put(ptr(f->hierarchy[4])+0x10, bracelet.count);
    put(ptr(f->hierarchy[4])+0x12, bracelet.count);
    put(ptr(f->pool)+4*0x380+0x100, ptr(wrist_cache));
    for (const bool equipped : {true, false})
    {
        const unsigned expected = equipped ? 15 : 7;
        put(f->base+0x66CE400, std::uint64_t(equipped ? 29 : 13));
        observation.serial++;
        require(r->prepare_character_move(f->owner,client,epoch,observation.serial,nullptr),
                "position transaction accepts current bracelet equipment");
        for (unsigned i : std::array<unsigned,5>{0,1,2,3,7})
        {
            parent.prepare(*f,0,starts[i],counts[i]);
            native_character_refresh::RuntimeTestAccess::observe(observation,capture);
        }
        require(r->finish_native_seek(epoch,observation.serial), "position obtains fresh parent pose");
        for (unsigned i=0;i<(equipped ? 4u : 3u);++i)
        {
            NativeCall child;
            child.prepare(*f,i+1,0,cloth_pose::mapping::rigs[i].count);
            cloth_pose::Runtime::invoke_hierarchy(nullptr,child.processing.data(),&NativeCall::evaluate);
            if (i==3)
            {
                require(child.inputs[bracelet.count-1].values[8]==77, "native wrist solver keeps its simulated tail");
                require(r->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::pending,
                        "equipped wrist must settle before placement completes");
            }
            cloth_pose::NativeSeekTestAccess::acknowledge(*r,i);
        }
        const auto done = r->native_seek_status();
        require(done.state==cloth_pose::Runtime::NativeSeekState::ready && done.expected_children==expected &&
                done.captured_children==expected && done.reset_children==expected,
                "position becomes ready with all and only the equipped attachments");
        r->cancel_native_seek(client);
    }
    std::printf("Native cloth seek: %u checks passed; fixture native boundaries, no live game.\n",checks);
}
