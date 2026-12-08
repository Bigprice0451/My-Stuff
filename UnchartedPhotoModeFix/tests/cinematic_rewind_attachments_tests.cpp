#include "native_cloth_seek_fixture.hpp"
#include "../src/cinematic_rewind_attachments.hpp"

using namespace native_cloth_test;

namespace
{
Fixture *active_fixture=nullptr;
cloth_pose::Runtime *active_cloth=nullptr;
unsigned releases=0;
bool retire_during_release=false;
bool restore_head_on_release=true;
bool revoke_during_release=false;

void release_overrides()
{
    ++releases;
    active_cloth->release();
    // A complete body release restores this input. Starting with a non-finite
    // value makes a successful arm prove that its cache preflight ran AFTER us.
    if(restore_head_on_release)active_fixture->cache[44]=joint();
    if(retire_during_release)put(ptr(active_fixture->actors[0])+0xBC,std::uint32_t{999});
    if(revoke_during_release){native_photo_callback::ExitFence exit;}
}
}

int main()
{
    auto fixture=std::make_unique<Fixture>();
    auto cloth=std::make_unique<cloth_pose::Runtime>();
    active_fixture=fixture.get();active_cloth=cloth.get();
    require(cloth->initialize(fixture->base),"real private cloth runtime initialized");
    cloth_pose::NativeSeekTestAccess::install(*cloth);
    body_pose::Runtime::OwnerSnapshot owner{ptr(fixture->indirect[0]),fixture->owner.player,
        0x11223344,fixture->owner.data,ptr(fixture->skeleton[0]),fixture->owner.hierarchy,10,17,false};
    cinematic_rewind::SeekRequest request{};
    request.photo_epoch=0x100000003ULL;request.serial=0x200000005ULL;request.actor_count=1;
    request.actors[0]={owner.indirect,owner.player,owner.animation,owner.data,owner.generation};
    void *client=reinterpret_cast<void *>(0x12345678);
    auto arm=[&](const auto &candidate)
    {return cinematic_rewind_attachments::arm(owner,*cloth,client,candidate,&release_overrides,nullptr);};

    auto invalid=request;
    for(unsigned field=0;field<5;++field)
    {
        invalid=request;
        auto &identity=invalid.actors[0];
        switch(field)
        {
        case 0:++identity.indirect;break;
        case 1:++identity.actor;break;
        case 2:++identity.animation;break;
        case 3:++identity.data;break;
        default:++identity.generation;break;
        }
        require(!arm(invalid)&&releases==0,"every historical owner identity field must match before release");
    }
    invalid=request;invalid.actor_count=2;invalid.actors[1]=invalid.actors[0];
    require(!arm(invalid)&&releases==0,"duplicate selected actor rejects before release");
    invalid=request;invalid.actor_count=0;
    require(!arm(invalid)&&releases==0,"empty cohort rejects before release");
    invalid=request;invalid.actor_count=static_cast<std::uint32_t>(invalid.actors.size()+1);
    require(!arm(invalid)&&releases==0,"oversize cohort rejects before indexing actors");
    invalid=request;invalid.photo_epoch=0;
    require(!arm(invalid)&&releases==0,"zero epoch rejects before release");
    invalid=request;invalid.serial=0;
    require(!arm(invalid)&&releases==0,"zero serial rejects before release");
    require(!cinematic_rewind_attachments::arm(owner,*cloth,nullptr,request,&release_overrides,nullptr)&&releases==0,
        "missing provenance client cannot release overrides");
    require(!cinematic_rewind_attachments::arm(owner,*cloth,client,request,nullptr,nullptr)&&releases==0,
        "missing release barrier cannot arm cloth");
    const auto saved_owner=owner;owner.animation=0;
    require(!arm(request)&&releases==0,"incomplete historical body owner cannot release overrides");owner=saved_owner;

    fixture->cache[44].values[0]=std::numeric_limits<float>::quiet_NaN();
    require(arm(request)&&releases==1,"ordered override release restores native cache before actual cloth preflight");
    auto status=cloth->native_seek_status();
    require(status.state==cloth_pose::Runtime::NativeSeekState::pending&&status.epoch==request.photo_epoch&&
        status.serial==request.serial,"exact 64-bit seek tag reaches concrete native cloth owner");
    require(cinematic_rewind_attachments::poll(*cloth,request)==cinematic_rewind::AttachmentState::pending,
        "missing native parent capture remains pending");
    cinematic_rewind_attachments::cancel(*cloth,3,5);
    require(cloth->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::pending,
        "truncated 32-bit cancellation cannot cancel current native seek");
    invalid=request;++invalid.serial;
    require(cinematic_rewind_attachments::poll(*cloth,invalid)==cinematic_rewind::AttachmentState::failed,
        "wrong transaction cannot claim attachment progress");
    cloth_pose::NativeSeekTestAccess::timeout(*cloth);
    require(cinematic_rewind_attachments::poll(*cloth,request)==cinematic_rewind::AttachmentState::failed,
        "poll still executes timeout when finish rejects incomplete parent capture");
    cinematic_rewind_attachments::cancel(*cloth,request.photo_epoch,request.serial);
    require(cloth->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::idle,
        "exact cancellation drains and clears failed native capture");

    retire_during_release=true;
    require(!arm(request)&&releases==2,"fresh generation preflight rejects actor retired during release");
    require(cloth->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::idle,
        "stale historical match does not leave a native arm behind");
    retire_during_release=false;put(ptr(fixture->actors[0])+0xBC,std::uint32_t{10});
    require(arm(request)&&releases==3,"matching historical identity can arm after fresh lifetime validation");

    NativeCall parent;
    native_character_refresh::CohortObservation observation{request.actors[0],client,
        request.photo_epoch,request.serial,2};
    constexpr std::array<std::uint16_t,8> starts{0,205,267,305,377,460,567,626},counts{205,62,38,72,83,107,59,25};
    for(unsigned segment:std::array<unsigned,5>{0,1,2,3,7})
    {
        parent.prepare(*fixture,0,starts[segment],counts[segment]);
        native_character_refresh::RuntimeTestAccess::observe(observation,[&]
            {cloth_pose::Runtime::observe_hierarchy(nullptr,parent.processing.data());});
    }
    require(cinematic_rewind_attachments::poll(*cloth,request)==cinematic_rewind::AttachmentState::pending,
        "complete native parent still waits for child capture and native reset");
    for(unsigned rig=0;rig<3;++rig)
    {
        NativeCall child;child.prepare(*fixture,rig+1,0,cloth_pose::mapping::rigs[rig].count);
        cloth_pose::Runtime::invoke_hierarchy(nullptr,child.processing.data(),&NativeCall::evaluate);
        require(cinematic_rewind_attachments::poll(*cloth,request)==cinematic_rewind::AttachmentState::pending,
            "child output alone cannot claim the missing solver reset");
        cloth_pose::NativeSeekTestAccess::acknowledge(*cloth,rig);
    }
    require(cinematic_rewind_attachments::poll(*cloth,request)==cinematic_rewind::AttachmentState::ready,
        "adapter returns ready only after concrete all-child capture/reset checks");
    cloth_pose::NativeSeekTestAccess::fail_collider(*cloth,1);
    require(cinematic_rewind_attachments::poll(*cloth,request)==cinematic_rewind::AttachmentState::failed,
        "adapter propagates loss of current native collider validity");
    cinematic_rewind_attachments::cancel(*cloth,request.photo_epoch,request.serial);
    require(cloth->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::idle,
        "final exact release leaves no attachment arm");

    // A subsequent native scene sample can advance headb while the paused
    // child's rigid cache stays unchanged. An aborted snapshot must not erase
    // the earlier proved pairing and rebase old anchors onto the newer headb.
    restore_head_on_release=false;
    fixture->cache[44]=joint();++request.serial;
    require(arm(request),"validated baseline retained before later native sample");
    fixture->cache[44].values[8]=10;
    ++request.serial;
    fixture->child_cache[1][4].values[0]=std::numeric_limits<float>::quiet_NaN();
    require(!arm(request),"transient second-child read failure aborts baseline publication");
    fixture->child_cache[1][4].values[0]=1;
    ++request.serial;
    require(arm(request),"retry accepts stable unchanged followers with retained valid pairing");
    observation.serial=request.serial;
    for(unsigned segment:std::array<unsigned,5>{0,1,2,3,7})
    {
        parent.prepare(*fixture,0,starts[segment],counts[segment]);
        if(segment==0)parent.outputs[45].values[3]=20;
        native_character_refresh::RuntimeTestAccess::observe(observation,[&]
            {cloth_pose::Runtime::observe_hierarchy(nullptr,parent.processing.data());});
    }
    require(cinematic_rewind_attachments::poll(*cloth,request)==cinematic_rewind::AttachmentState::pending,
        "retried parent decode still requires children");
    for(unsigned rig=0;rig<3;++rig)
    {
        NativeCall child;const auto &mapping=cloth_pose::mapping::rigs[rig];
        child.prepare(*fixture,rig+1,0,mapping.count);
        cloth_pose::Runtime::invoke_hierarchy(nullptr,child.processing.data(),&NativeCall::evaluate);
        for(unsigned j=0;j<mapping.followers;++j)if(mapping.face[j]&&mapping.parent[j]>=377&&mapping.parent[j]<626)
            require(std::abs(child.outputs[j+1].values[3]-15)<0.0001f,
                "aborted/retried capture preserves original paired headb for unchanged missing-face anchors");
    }
    cinematic_rewind_attachments::cancel(*cloth,request.photo_epoch,request.serial);
    // A valid callback may be revoked while its override barrier is draining.
    // Neither that stale callback nor an unscoped caller may re-arm attachment
    // ownership after release. The later new callback is independently valid.
    const auto releases_before=releases;
    require(!cinematic_rewind_attachments::arm(owner,*cloth,client,request,&release_overrides,
                &native_photo_callback::authorized)&&releases==releases_before,
            "unscoped host arm cannot release or publish attachment state");
    {
        native_photo_callback::Scope callback(native_photo_callback::Kind::update);
        revoke_during_release=true;
        require(!cinematic_rewind_attachments::arm(owner,*cloth,client,request,&release_overrides,
                    &native_photo_callback::authorized),"revocation during override release refuses actual cloth arm");
        require(cloth->native_seek_status().state==cloth_pose::Runtime::NativeSeekState::idle,
                "release-barrier revocation leaves native attachment owner idle");
        revoke_during_release=false;
    }
    {
        native_photo_callback::Scope callback(native_photo_callback::Kind::update);
        require(cinematic_rewind_attachments::arm(owner,*cloth,client,request,&release_overrides,
                    &native_photo_callback::authorized),"new authorized callback can arm after completed exit fence");
    }
    cinematic_rewind_attachments::cancel(*cloth,request.photo_epoch,request.serial);
    std::printf("Cinematic rewind attachment composition: %u checks passed. Actual adapters; no game process.\n",checks);
}
