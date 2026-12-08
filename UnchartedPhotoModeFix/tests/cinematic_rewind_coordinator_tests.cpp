#include "native_cinematic_scene_fixture.hpp"
#include <windows.h>
namespace client_gate_probe
{
inline SRWLOCK *target=nullptr;
inline unsigned acquired=0;
inline void acquire(SRWLOCK *gate)
{
    if(gate==target)++acquired;
    ::AcquireSRWLockExclusive(gate);
}
}
// Instrument actual gate calls without changing their synchronization or
// replacing the coordinator/client implementations with a mirrored model.
#define AcquireSRWLockExclusive client_gate_probe::acquire
#include "../src/cinematic_rewind_coordinator.hpp"
#undef AcquireSRWLockExclusive
#include "../src/photo_playback_runtime.hpp"
#include <memory>
#include <thread>
#include <vector>

using namespace cinematic_scene_fixture;
using cinematic_rewind::Coordinator;
using cinematic_rewind::Input;
using cinematic_rewind::AttachmentState;
using native_cinematic_rewind::Runtime;
namespace
{
Memory *memory=nullptr;
bool frozen=true;
bool read_memory(std::uintptr_t at,void *out,std::size_t size){return (*memory)(at,out,size);}
bool is_frozen(std::uintptr_t){return frozen;}
native_character_refresh::Runtime refresh;
struct AttachmentFixture
{
    bool accepts=true;
    AttachmentState state=AttachmentState::pending;
    unsigned armed=0,polled=0,cancelled=0;
    std::uint64_t epoch=0,serial=0;
    static bool arm(void *self,const cinematic_rewind::SeekRequest &request)
    {
        auto &f=*static_cast<AttachmentFixture*>(self);++f.armed;
        f.epoch=request.photo_epoch;f.serial=request.serial;return f.accepts;
    }
    static AttachmentState poll(void *self,const cinematic_rewind::SeekRequest &request)
    {
        auto &f=*static_cast<AttachmentFixture*>(self);++f.polled;
        require(request.photo_epoch==f.epoch&&request.serial==f.serial,"attachment poll uses exact accepted provenance");
        return f.state;
    }
    static void cancel(void *self,std::uint64_t epoch,std::uint64_t serial)
    {
        auto &f=*static_cast<AttachmentFixture*>(self);++f.cancelled;
        require(epoch==f.epoch&&serial==f.serial,"attachment release uses its own epoch and serial");
    }
    cinematic_rewind::Attachments hooks(){return {this,&arm,&poll,&cancel};}
};
class PhotoClockFixture
{
public:
    PhotoClockFixture()
    {
        image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x4000000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        clocks=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x1000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        require(image&&clocks,"allocate private real Photo pause-owner fixture");
        image_base=reinterpret_cast<std::uintptr_t>(image);
        *reinterpret_cast<std::uintptr_t*>(clocks)=image_base+0x28FB968;
        *reinterpret_cast<std::uintptr_t*>(image+0x37E0250)=reinterpret_cast<std::uintptr_t>(clocks);
        *reinterpret_cast<std::uintptr_t*>(image+0x3FE1088)=reinterpret_cast<std::uintptr_t>(clocks);
        for(unsigned i=0;i<9;++i)pause(i)=3;
    }
    ~PhotoClockFixture(){VirtualFree(clocks,0,MEM_RELEASE);VirtualFree(image,0,MEM_RELEASE);}
    std::int16_t &pause(unsigned i){return *reinterpret_cast<std::int16_t*>(clocks+0xA0+i*0x70);}
    void verify(int owned)
    {for(unsigned i=0;i<9;++i)require(pause(i)==((i<3||i==5)?owned:3),"combined coordinator preserves unrelated native pause owners");}
    unsigned char *image=nullptr,*clocks=nullptr;
    std::uintptr_t image_base=0;
    photo_playback::Runtime playback;
};
Coordinator *clock_coordinator=nullptr;
PhotoClockFixture *clock_fixture=nullptr;
unsigned override_releases=0;
unsigned resume_commits=0;
bool invalidate_during_release=false;
bool coordinated_resume(){return clock_coordinator->before_resume();}
bool coordinated_commit(){++resume_commits;return clock_coordinator->commit_resume();}
void coordinated_release()
{
    require(clock_fixture->pause(0)==4,"override release still precedes first native clock write");
    ++override_releases;
    if(invalidate_during_release)clock_fixture->playback.invalidate_input();
}
}
namespace native_character_refresh
{
struct RuntimeTestAccess
{
    static SRWLOCK *gate(Runtime &r){return &r.gate_;}
};
}
namespace native_cinematic_rewind
{
struct RuntimeTestAccess
{
    static SRWLOCK *gate(Runtime &r){return &r.gate_;}
    static void prepare(Runtime &r,Memory &m)
    {
        memory=&m;add_registry(m);m.byte(base+0x3EC258C,1);
        r.base_=base;r.size_=image_size;r.ready_=true;r.refresh_=&refresh;
        r.reader_=&read_memory;r.frozen_=&is_frozen;r.state_.status=Status::idle;
    }
    static SeekRequest stage(Runtime &r,bool committed)
    {
        const auto scene=r.read_scene();require(bool(scene),"coordinator fixture actor set is complete");
        r.pending_scene_=*scene;r.state_.serial=++r.next_serial_;r.state_.target_time=2.0f;
        r.state_.pending=true;r.state_.status=Status::queued;r.state_.failure=Failure::none;
        r.cancelled_=false;r.closing_=false;r.committed_=committed;
        r.state_.audio_restore_required=committed;
        SeekRequest request{r.state_.photo_epoch,r.state_.serial,2.0f,r.state_.scene,scene->actors,{}};
        for(std::size_t i=0;i<scene->scenes[0].actor_count;++i)
        {
            const auto &a=scene->scenes[0].actors[i];
            request.actors[i]={a.handle.indirect,a.actor,a.animation,a.data,a.handle.generation};
        }
        r.pending_request_=request;return request;
    }
    static void decoded(Runtime &r)
    {
        r.state_.pending=false;r.state_.waiting_attachments=true;r.state_.status=Status::waiting_attachments;
        r.state_.audio_restore_required=true;r.state_.current_time=r.state_.target_time;
    }
    static void audio_recovered(Runtime &r)
    {r.state_.audio_restore_required=false;}
};
}
namespace cinematic_rewind
{
struct CoordinatorTestAccess
{
    static bool arm(Coordinator &c,const SeekRequest &request){return c.before_queue(&c,request);}
    static bool holding(const Coordinator &c){return c.policy_.holding();}
};
}
using native_cinematic_rewind::RuntimeTestAccess;
using cinematic_rewind::CoordinatorTestAccess;

int main()
{
    std::optional<native_photo_callback::Scope> callback(std::in_place,native_photo_callback::Kind::update);
    Coordinator unavailable;
    require(unavailable.update({}).allow_space_toggle&&unavailable.before_resume()&&unavailable.commit_resume()&&
            unavailable.prepare_exit(true)&&unavailable.commit_exit(true),
            "unbound coordinator preserves ordinary Photo controls");
    const auto storage=std::make_unique<Runtime>();auto &runtime=*storage;
    Memory m;RuntimeTestAccess::prepare(runtime,m);
    Coordinator c;AttachmentFixture attachments;
    require(!c.bind(runtime,{}),"missing attachment lifecycle refuses binding");
    require(c.bind(runtime,attachments.hooks())&&c.bind(runtime,attachments.hooks()),"complete dependencies bind once idempotently");
    AttachmentFixture different;
    require(!c.bind(runtime,different.hooks()),"bound attachment owner cannot be replaced in flight");

    Input input{7,0,true,true,false,false,false,true};
    auto action=c.update(input);
    require(!action.pause_requested&&action.allow_space_toggle,"entry does not invent a key or clock write");
    const auto verify_idle=[&](bool active,const char *message)
    {
        Input idle=input;idle.active=active;
        c.update(idle); // Establish entry/exit before measuring ordinary frames.
        unsigned reads=0;
        m.before_read=[&](Memory &,std::uintptr_t){++reads;};
        client_gate_probe::target=RuntimeTestAccess::gate(runtime);
        client_gate_probe::acquired=0;
        bool unchanged_controls=true;
        const auto old_armed=attachments.armed,old_polled=attachments.polled,old_cancelled=attachments.cancelled;
        for(unsigned frame=0;frame<1000;++frame)
        {
            idle.now=frame/60.;
            const auto result=c.update(idle);
            unchanged_controls=unchanged_controls&&!result.pause_requested&&result.allow_space_toggle;
        }
        const auto acquired=client_gate_probe::acquired;
        client_gate_probe::target=nullptr;m.before_read={};
        require(acquired==2000,message);
        require(reads==0,"idle coordinator performs no native scene/process reads");
        require(unchanged_controls&&attachments.armed==old_armed&&attachments.polled==old_polled&&
                attachments.cancelled==old_cancelled,"idle checks preserve controls and create no attachment work");
    };
    verify_idle(false,"ordinary gameplay uses only maintenance and copied-state client gates");
    verify_idle(true,"frozen Photo without reverse uses only maintenance and copied-state client gates");
    require(c.before_resume()&&runtime.snapshot().photo_epoch==0,
            "cancellable resume preparation does not capture a playback lifetime");
    client_gate_probe::target=native_character_refresh::RuntimeTestAccess::gate(refresh);
    client_gate_probe::acquired=0;
    require(c.commit_resume()&&runtime.snapshot().lower_bound==2.5f,"final ordinary Space commit captures the native playback lower bound");
    client_gate_probe::target=nullptr;
    require(client_gate_probe::acquired==0,"final commit does not enter or wait on the native refresh service gate");
    verify_idle(true,"armed native playback retains a scan-free idle path until reverse is requested");
    input.now=0.03;input.playing=true;input.frozen=false;c.update(input);
    input.now=0.06;input.tab_down=true;action=c.update(input);
    require(action.pause_requested&&!action.allow_space_toggle,"held Tab requests existing Photo owner pause and consumes Space");
    input.now=0.09;action=c.update(input);
    require(action.pause_requested&&!action.allow_space_toggle,"until actual freeze only a pause directive is emitted");

    // Native cohort scheduling and receiver/audio bodies have their own exact
    // fixtures. Here the completed phases are explicit boundary observations,
    // so controller tests cannot accidentally execute native process addresses.
    auto request=RuntimeTestAccess::stage(runtime,true);
    require(CoordinatorTestAccess::arm(c,request)&&attachments.armed==1,"before-queue arms copied native attachment tag");
    input.now=0.12;input.playing=false;input.frozen=true;action=c.update(input);
    require(!action.pause_requested&&!action.allow_space_toggle,"pending seek cannot create a second pause owner");
    input.now=0.15;input.space_down=true;action=c.update(input);
    require(!action.allow_space_toggle&&!CoordinatorTestAccess::holding(c),"first Space stops reverse without resuming");
    require(attachments.cancelled==0,"committed cancellation preserves required attachment recovery");
    RuntimeTestAccess::decoded(runtime);
    input.now=0.18;input.space_down=false;input.tab_down=false;action=c.update(input);
    require(!action.allow_space_toggle&&runtime.snapshot().waiting_attachments,"native actor completion still waits for accessory acknowledgement");
    require(!c.before_resume(),"Space preparation cannot bypass pending cloth");
    require(!c.commit_resume(),"commit independently refuses undrained native or attachment work");
    attachments.state=AttachmentState::failed;
    input.now=0.21;c.update(input);
    require(runtime.snapshot().waiting_attachments&&runtime.snapshot().failure==native_cinematic_rewind::Failure::attachment,
            "failed accessory sample remains a visible blocked recovery");
    attachments.state=AttachmentState::ready;
    input.now=0.24;action=c.update(input);
    require(!runtime.snapshot().waiting_attachments&&runtime.snapshot().acknowledged_serial==request.serial,
            "matching settled accessory acknowledgement drains the wait");
    unsigned preparation_reads=0;
    m.before_read=[&](Memory &,std::uintptr_t){++preparation_reads;};
    require(c.before_resume(),"drained preparation permits the later commit to attempt audio recovery");
    require(c.prepare_exit(true),"drained normal-exit preparation also defers native audio recovery");
    m.before_read={};
    require(preparation_reads==0&&runtime.snapshot().audio_restore_required&&
            runtime.snapshot().failure!=native_cinematic_rewind::Failure::audio_resume,
            "preparation makes no native scene/audio read or audio restoration side effect");
    {
        native_photo_callback::ExitFence teardown;
        require(!c.commit_resume()&&runtime.snapshot().audio_restore_required,
                "revoked preparation cannot start audio and retains its recovery obligation");
    }
    callback.reset();callback.emplace(native_photo_callback::Kind::update);
    require(!c.commit_exit(true)&&runtime.snapshot().audio_restore_required&&
            runtime.snapshot().failure==native_cinematic_rewind::Failure::audio_resume,
            "normal exit's final audio failure keeps its recovery obligation");
    require(!c.commit_resume()&&runtime.snapshot().failure==native_cinematic_rewind::Failure::audio_resume,
            "unavailable native audio cannot falsely authorize a resume");
    RuntimeTestAccess::audio_recovered(runtime);
    require(c.before_resume()&&c.commit_resume(),"a recovered scene permits the existing Photo owner to resume");
    input.now=0.27;input.reverse_controls_allowed=false;action=c.update(input);
    require(action.allow_space_toggle&&!action.pause_requested,"native Photo UI visibility does not disable ordinary Space");

    input.reverse_controls_allowed=true;input.now=0.30;c.update(input);
    input.now=0.33;input.playing=true;input.frozen=false;input.tab_down=true;c.update(input);
    require(CoordinatorTestAccess::holding(c),"a fresh Tab starts a new reverse hold after recovery");
    input.reverse_controls_allowed=false;input.now=0.36;action=c.update(input);
    require(!CoordinatorTestAccess::holding(c)&&!action.pause_requested,"focus or overlay loss cancels reverse without resuming time");

    input.now=0.39;input.reverse_controls_allowed=true;input.playing=false;input.frozen=true;
    input.tab_down=false;c.update(input);require(c.before_resume()&&c.commit_resume(),"exit fixture has a current native lifetime");
    request=RuntimeTestAccess::stage(runtime,true);
    require(CoordinatorTestAccess::arm(c,request),"exit fixture attachment arm accepted");
    RuntimeTestAccess::decoded(runtime);attachments.state=AttachmentState::pending;
    require(!c.prepare_exit(true),"normal exit waits for pending native recovery");
    require(!c.commit_exit(true),"normal exit's final commit independently rejects pending native recovery");
    require(c.prepare_exit(false),"forced exit is never vetoed by pending recovery");
    require(c.commit_exit(false),"forced exit's final recovery attempt never vetoes native teardown");
    require(runtime.snapshot().waiting_attachments,"forced preparation does not fabricate completion");
    m.byte(base+0x3EC258C,0);
    c.after_exit(false);
    require(attachments.cancelled>=1&&runtime.snapshot().audio_restore_required,
            "after native forced exit releases capture but retains an unrecovered live scene");
    m.word(descriptor+0x18,0xAB2104B9);
    input.active=false;input.epoch=0;input.now=0.40;c.update(input);
    require(!runtime.snapshot().audio_restore_required&&!runtime.snapshot().waiting_attachments,
            "late native scene retirement completes through maintenance without a second exit callback");

    bool foreign_normal=true,foreign_forced=false,foreign_arm=true;
    std::thread foreign([&]
    {
        foreign_normal=c.prepare_exit(true);foreign_forced=c.prepare_exit(false);
        foreign_arm=CoordinatorTestAccess::arm(c,request);
    });foreign.join();
    require(!foreign_normal&&foreign_forced&&!foreign_arm,"foreign thread cannot borrow Photo input/audio ownership or veto forced exit");

    m.word(descriptor+0x18,cinematic_state::detail::playing_hash);m.byte(base+0x3EC258C,1);
    input.epoch=8;input.now=0.42;input.active=true;input.tab_down=true;action=c.update(input);
    require(!action.pause_requested&&action.allow_space_toggle,"held Tab cannot leak across a new Photo epoch");
    require(c.before_resume()&&c.commit_resume(),"new Photo epoch arms independently after old lifetime retirement");
    auto stale=request;
    require(!CoordinatorTestAccess::arm(c,stale),"old Photo tag cannot arm new-session cloth capture");
    input.tab_down=false;input.now=0.45;c.update(input);
    request=RuntimeTestAccess::stage(runtime,false);
    require(CoordinatorTestAccess::arm(c,request),"uncommitted fixture arms before its category result");
    const auto old_cancel=attachments.cancelled;
    runtime.cancel(8,false);input.now=0.48;c.update(input);
    require(attachments.cancelled==old_cancel+1,"rejected uncommitted work retires its otherwise unused capture arm");
    require(c.prepare_exit(true)&&c.commit_exit(true),"normal exit proceeds when no native recovery remains");
    m.byte(base+0x3EC258C,0);c.after_exit(true);
    require(runtime.snapshot().status==native_cinematic_rewind::Status::idle,"normal post-exit clears the old client session");

    // Composition with the actual pause-owner implementation, using only
    // private allocated clock data. This checks the root integration contract,
    // beyond separately asserting a policy's returned flags.
    Memory clock_memory;const auto clock_runtime_storage=std::make_unique<Runtime>();
    auto &clock_runtime=*clock_runtime_storage;RuntimeTestAccess::prepare(clock_runtime,clock_memory);
    Coordinator clock_controller;AttachmentFixture clock_attachments;
    require(clock_controller.bind(clock_runtime,clock_attachments.hooks()),"clock composition dependencies bound");
    PhotoClockFixture photo;clock_coordinator=&clock_controller;clock_fixture=&photo;
    auto before=photo.playback.before_update(photo.image_base);
    photo.image[0x3EC258C]=1;photo.image[0x3EC2593]=1;
    for(unsigned i:{0,1,2,5})++photo.pause(i);
    Input clock_input{30,0,true,true,false,false,false,true};
    auto directive=clock_controller.update(clock_input);
    require(!photo.playback.after_update(photo.image_base,before,true,false,&coordinated_release,
        directive.pause_requested,directive.allow_space_toggle,&coordinated_resume,&coordinated_commit),"combined entry observes existing native owner");
    const auto clock_update=[&](bool space,bool tab,bool playing,bool actual_frozen,bool reverse_allowed=true)
    {
        clock_input.now+=0.03;clock_input.space_down=space;clock_input.tab_down=tab;
        clock_input.playing=playing;clock_input.frozen=actual_frozen;clock_input.reverse_controls_allowed=reverse_allowed;
        const auto command=clock_controller.update(clock_input);
        return photo.playback.after_update(photo.image_base,photo.playback.before_update(photo.image_base),true,space,
            &coordinated_release,command.pause_requested,command.allow_space_toggle,&coordinated_resume,&coordinated_commit);
    };
    callback.reset();
    std::thread migrated_resume([&]
    {
        native_photo_callback::Scope native_callback(native_photo_callback::Kind::update);
        require(bool(native_callback),"migrated Photo worker obtains native callback authorization");
        require(clock_update(true,false,false,true),"ordinary Space resumes on a different native Photo worker");
    });migrated_resume.join();
    callback.emplace(native_photo_callback::Kind::update);photo.verify(3);
    clock_update(false,false,true,false);
    require(clock_update(false,true,true,false),"Tab pauses through the one existing native owner");photo.verify(4);
    require(override_releases==1,"Tab pause does not release frozen override ownership");
    require(!clock_update(true,true,false,false),"Space during reverse is consumed by the actual pause adapter");photo.verify(4);
    require(!clock_update(true,false,false,true),"held consumed Space cannot resume after reverse ends");photo.verify(4);
    clock_update(false,false,false,true);
    require(clock_update(true,false,false,true),"later fresh Space resumes after cancellation drain");photo.verify(3);
    require(override_releases==2,"only two successful resumes release overrides");
    clock_update(false,false,true,false,false);
    require(clock_update(true,false,true,false,false),"native UI visible still permits ordinary Space pause");photo.verify(4);
    clock_update(false,false,false,true);
    // Actual pause-owner revision race: preparation succeeded, but the release
    // barrier observed lost focus. The final audio/lower-bound commit must not
    // run after that cancellation. Retained audio work remains available for a
    // fresh attempt, instead of playing while the original clocks stay frozen.
    auto revision_request=RuntimeTestAccess::stage(clock_runtime,true);
    require(CoordinatorTestAccess::arm(clock_controller,revision_request),"revision race has a real armed attachment tag");
    RuntimeTestAccess::decoded(clock_runtime);clock_attachments.state=AttachmentState::ready;
    clock_update(false,false,false,true);
    const auto commits_before=resume_commits;
    invalidate_during_release=true;
    require(!clock_update(true,false,false,true),"release-barrier input invalidation aborts the final clock commit");
    invalidate_during_release=false;
    photo.verify(4);
    require(resume_commits==commits_before&&clock_runtime.snapshot().audio_restore_required&&
            clock_runtime.snapshot().failure!=native_cinematic_rewind::Failure::audio_resume,
            "cancelled preparation neither activates audio nor clears its retained obligation");
    RuntimeTestAccess::audio_recovered(clock_runtime);
    clock_update(false,false,false,true);
    clock_input.now+=0.03;clock_input.space_down=true;
    directive=clock_controller.update(clock_input);
    require(directive.allow_space_toggle,"resume is initially eligible before a simulated worker completion");
    RuntimeTestAccess::stage(clock_runtime,true);RuntimeTestAccess::decoded(clock_runtime);
    callback.reset();
    std::thread migrated_pending([&]
    {
        native_photo_callback::Scope native_callback(native_photo_callback::Kind::update);
        require(!photo.playback.after_update(photo.image_base,photo.playback.before_update(photo.image_base),true,true,
            &coordinated_release,directive.pause_requested,directive.allow_space_toggle,&coordinated_resume,&coordinated_commit),
                "migrated callback still rejects late pending recovery before pause-count mutation");
        require(!clock_controller.prepare_exit(true)&&clock_controller.prepare_exit(false),
            "migrated callback preserves normal-exit drain and unvetoed forced-exit semantics");
    });migrated_pending.join();
    callback.emplace(native_photo_callback::Kind::update);
    photo.verify(4);require(override_releases==3,"late recovery veto adds no release after the earlier cancelled barrier");
    std::printf("Cinematic rewind coordinator: %u checks passed. No game process opened.\n",checks);
}
