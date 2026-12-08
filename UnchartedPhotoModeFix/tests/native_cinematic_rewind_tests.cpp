#include "native_cinematic_scene_fixture.hpp"
#include "../src/native_cinematic_rewind.hpp"
#include <atomic>
#include <memory>
#include <thread>

using namespace cinematic_scene_fixture;
using native_cinematic_rewind::Runtime;
using native_cinematic_rewind::Status;
using native_cinematic_rewind::Failure;
namespace
{
Memory *memory=nullptr;
unsigned reads=0;
bool frozen=true;
bool read_memory(std::uintptr_t at,void *out,std::size_t size)
{++reads;return (*memory)(at,out,size);}
bool is_frozen(std::uintptr_t){return frozen;}
native_character_refresh::Runtime refresh;
bool audio_queue_accept=false;
unsigned audio_queue_calls=0;
std::uint32_t audio_queue(void*,std::uint32_t id,const void*)
{++audio_queue_calls;return audio_queue_accept?id:0;}
}
namespace native_cinematic_audio
{
struct AudioTestAccess
{
    static void pending(Runtime &runtime,std::uint32_t id)
    {
        runtime.base_=base;runtime.size_=image_size;runtime.ready_=true;
        runtime.owner_thread_=GetCurrentThreadId();runtime.reader_=&read_memory;runtime.queue_=&audio_queue;
        runtime.retain(id);
    }
};
}
namespace native_cinematic_rewind
{
struct RuntimeTestAccess
{
    static void prepare(Runtime &runtime,Memory &m)
    {
        memory=&m;add_registry(m);m.byte(base+0x3EC258C,1);
        runtime.base_=base;runtime.size_=image_size;runtime.ready_=true;
        runtime.refresh_=&refresh;runtime.reader_=&read_memory;runtime.frozen_=&is_frozen;
        runtime.state_.status=Status::idle;
    }
    static native_character_refresh::CohortTicket stage(Runtime &r,float target)
    {
        const auto scene=r.read_scene();require(bool(scene),"staged fixture scene is fully guarded");
        r.pending_scene_=*scene;r.state_.serial=++r.next_serial_;r.state_.pending=true;
        r.state_.target_time=target;r.state_.status=Status::queued;r.cancelled_=false;
        native_character_refresh::CohortTicket ticket{};ticket.client=&r;ticket.epoch=r.state_.photo_epoch;
        ticket.serial=r.state_.serial;ticket.count=scene->actors;
        for(std::size_t i=0;i<scene->scenes[0].actor_count;++i)
        {
            const auto &a=scene->scenes[0].actors[i];
            ticket.owners[i]={a.handle.indirect,a.actor,a.animation,a.data,a.handle.generation};
        }
        r.pending_request_={ticket.epoch,ticket.serial,target,r.state_.scene,ticket.count,ticket.owners};
        return ticket;
    }
    static bool validate(Runtime&r,const native_character_refresh::CohortTicket&t)
    {return r.validate_callback(&r,t);}
    static void committed(Runtime&r)
    {r.committed_=true;r.state_.audio_restore_required=true;r.state_.current_time=r.state_.target_time;}
    static void complete(Runtime&r,const native_character_refresh::CohortTicket&t,bool complete)
    {
        native_character_refresh::CohortCompletion c{};c.members=t.count;c.collected=t.count;
        c.commit_started=c.committed=true;c.began=complete?t.count:t.count-1;
        c.completed={t.count,t.count,t.count};r.after_callback(&r,t,c);
    }
    static void hold(Runtime&r,std::atomic<bool>&entered,std::atomic<bool>&release)
    {Runtime::Guard guard(r);entered=true;while(!release.load())std::this_thread::yield();}
    static void orphan(Runtime&r,std::uint32_t id)
    {native_cinematic_audio::AudioTestAccess::pending(r.audio_runtime_,id);}
    static void retained_slave(Runtime&r,native_cinematic_scene::Handle handle)
    {r.session_.links.count=2;r.session_.scenes[1].process_handle=handle;}
};
}
using native_cinematic_rewind::RuntimeTestAccess;
int main()
{
    native_photo_callback::Scope callback(native_photo_callback::Kind::update);
    // Runtime retains bounded copies of complete multi-actor scenes. Production
    // owns one module-lifetime instance; independent fixtures use the heap so
    // their aggregate copies do not exhaust the Windows thread stack.
    const auto unavailable_storage=std::make_unique<Runtime>();auto &unavailable=*unavailable_storage;
    require(unavailable.begin_playback(1),"unavailable rewind never blocks ordinary Space");
    require(unavailable.cancel(1,true),"unavailable rewind cancellation is complete");
    require(unavailable.abandon_after_forced_exit(1),"unavailable rewind does not interfere with forced teardown");
    Memory m;const auto runtime_storage=std::make_unique<Runtime>();auto &runtime=*runtime_storage;
    RuntimeTestAccess::prepare(runtime,m);
    require(runtime.begin_playback(5),"initial native scene arms from paused playback point");
    auto s=runtime.snapshot();require(s.photo_epoch==5&&s.lower_bound==2.5f&&s.current_time==2.5f,"original lower bound captured exactly");
    for(std::size_t i=0;i<2;++i){m.put(chain_at(i)+0x238,4.0f);m.put(chain_at(i)+0x230,0.8f);}
    require(runtime.begin_playback(5)&&runtime.snapshot().lower_bound==2.5f,"later resume retains first lower bound");
    const auto before_reads=reads;
    for(unsigned i=0;i<50;++i)(void)runtime.snapshot();
    require(reads==before_reads,"UI snapshots never read or invoke native engine state");
    auto ticket=RuntimeTestAccess::stage(runtime,3.0f);
    require(RuntimeTestAccess::validate(runtime,ticket),"complete fresh staged owner accepted");
    auto stale=ticket;++stale.serial;
    require(!RuntimeTestAccess::validate(runtime,stale),"stale callback serial rejected");
    require(!runtime.begin_playback(5),"resume blocked before selected native jobs drain");
    RuntimeTestAccess::committed(runtime);
    require(runtime.cancel(5,false),"cancel drains a fixture with no outstanding service job");
    // The actual service completion remains responsible for the committed
    // callback even after cancellation; its separate native fixtures prove
    // that every frozen, generation-valid member is drained.
    RuntimeTestAccess::complete(runtime,ticket,true);
    s=runtime.snapshot();require(s.waiting_attachments&&s.audio_restore_required,"commit cancellation retains both recovery obligations");
    const auto done=runtime.completed_seek();
    require(done&&done->serial==ticket.serial&&done->actor_count==2&&done->actors[1].actor==actor(1),"attachment request owns copied actual identities");
    require(!runtime.acknowledge_attachments(6,ticket.serial,true),"different Photo session cannot acknowledge attachments");
    require(!runtime.acknowledge_attachments(5,ticket.serial+1,true),"different seek cannot acknowledge attachments");
    require(!runtime.begin_playback(5),"resume waits for native attachment settlement");
    require(runtime.acknowledge_attachments(5,ticket.serial,true),"matching native attachment completion accepted");
    require(!runtime.begin_playback(5)&&runtime.snapshot().failure==Failure::audio_resume,"failed audio restoration vetoes native resume");
    const auto retained=runtime.snapshot();
    m.bytes.erase(chain_at(1)+0x238);
    require(!runtime.begin_playback(5),"transient actor read failure is not scene destruction");
    require(runtime.snapshot().audio_restore_required&&runtime.snapshot().scene==retained.scene,"transient read failure preserves exact audio recovery identity");
    m.put(chain_at(1)+0x238,4.0f);
    require(!runtime.abandon_after_forced_exit(5),"forced cleanup cannot be claimed before native exit returns");
    m.byte(base+0x3EC258C,0);
    require(!runtime.abandon_after_forced_exit(5)&&runtime.snapshot().audio_restore_required,"forced exit retains unrecovered live-scene audio");
    m.word(descriptor+0x18,0xAB2104B9);
    require(runtime.abandon_after_forced_exit(5)&&!runtime.snapshot().audio_restore_required,"confirmed native scene retirement releases retained plan");

    Memory second;const auto other_storage=std::make_unique<Runtime>();auto &other=*other_storage;
    RuntimeTestAccess::prepare(other,second);
    require(other.begin_playback(9),"independent fixture arms");
    auto pending=RuntimeTestAccess::stage(other,2.0f);RuntimeTestAccess::committed(other);
    RuntimeTestAccess::complete(other,pending,false);
    require(other.snapshot().recovery_required&&!other.begin_playback(9),"incomplete native phase drain cannot resume a partial scene");
    second.pointer(node+8,0);
    require(other.begin_playback(10)&&!other.snapshot().recovery_required,"confirmed destroyed handle never resurrects old actors");

    Memory third;const auto barrier_storage=std::make_unique<Runtime>();auto &barrier=*barrier_storage;
    RuntimeTestAccess::prepare(barrier,third);
    require(barrier.begin_playback(12),"barrier fixture arms");
    std::atomic<bool> entered=false,release=false,cancel_started=false,cancel_finished=false;
    std::thread worker([&]{RuntimeTestAccess::hold(barrier,entered,release);});
    while(!entered.load())std::this_thread::yield();
    std::thread cancellation([&]{cancel_started=true;barrier.cancel(12,false);cancel_finished=true;});
    while(!cancel_started.load())std::this_thread::yield();
    require(!cancel_finished.load(),"cross-thread cancellation cannot bypass client native boundary");
    release=true;worker.join();cancellation.join();
    require(cancel_finished.load(),"cancellation completes after native boundary releases");
    require(barrier.cancel(12,true),"closing a drained scene succeeds");
    require(!barrier.seek_backward(12,0.1f),"closing Photo cannot accept a late seek");
    require(!barrier.cancel(13,false),"stale Photo epoch cannot cancel a new session");

    Memory fourth;const auto cleanup_storage=std::make_unique<Runtime>();auto &cleanup=*cleanup_storage;
    RuntimeTestAccess::prepare(cleanup,fourth);
    require(cleanup.begin_playback(18),"cleanup fixture arms");
    RuntimeTestAccess::orphan(cleanup,0x10001);
    require(cleanup.snapshot().pending_audio_cleanup,"retained sound cleanup is visible without native snapshot calls");
    require(!cleanup.maintenance()&&cleanup.snapshot().pending_audio_cleanup,"saturated queue keeps recovery ID across maintenance");
    fourth.byte(base+0x3EC258C,0);
    require(cleanup.abandon_after_forced_exit(18),"native forced exit does not trap Photo on a retired sound request");
    require(cleanup.snapshot().pending_audio_cleanup,"clearing a scene does not lose a pending sound ID");
    const auto calls_before=audio_queue_calls;
    bool foreign_cleanup=true;
    std::thread foreign([&]{foreign_cleanup=cleanup.maintenance();});foreign.join();
    require(!foreign_cleanup&&audio_queue_calls==calls_before,"foreign thread cannot invoke native sound cleanup");
    audio_queue_accept=true;
    require(cleanup.maintenance()&&!cleanup.snapshot().pending_audio_cleanup,"owning update drains retained sound after Photo exit");

    Memory linked_memory;const auto linked_storage=std::make_unique<Runtime>();auto &linked=*linked_storage;
    RuntimeTestAccess::prepare(linked,linked_memory);
    require(linked.begin_playback(21),"linked retirement fixture arms");
    RuntimeTestAccess::committed(linked);
    constexpr std::uintptr_t slave_node=0xA10000,slave=0xA20000,slave_state=0xA30000,slave_current=0xA40000,slave_descriptor=0xA50000;
    linked_memory.pointer(slave_node+8,slave);linked_memory.word(slave+0xBC,93);
    linked_memory.pointer(slave+0xC0,slave_state);linked_memory.pointer(slave_state,slave_current);
    linked_memory.pointer(slave_current+0x10,slave_descriptor);
    linked_memory.word(slave_descriptor+0x18,cinematic_state::detail::playing_hash);
    RuntimeTestAccess::retained_slave(linked,{slave_node,93});
    linked_memory.byte(base+0x3EC258C,0);linked_memory.word(descriptor+0x18,0xAB2104B9);
    require(!linked.abandon_after_forced_exit(21)&&linked.snapshot().audio_restore_required,
            "main scene retirement cannot discard a live linked process audio plan");
    linked_memory.pointer(slave_node+8,0);
    require(linked.abandon_after_forced_exit(21)&&!linked.snapshot().audio_restore_required,
            "all linked lifetimes retired releases scene plans without resurrection");
    std::printf("Native cinematic client: %u checks passed. No game process opened.\n",checks);
}
