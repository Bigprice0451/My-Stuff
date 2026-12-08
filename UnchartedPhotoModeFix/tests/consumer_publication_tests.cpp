// Isolated lock/lifetime tests. No hooks are installed and no game is opened.
// Each publication check runs against the real callback Scope/ExitFence. The
// fixtures hold an existing consumer lock, revoke a waiting callback, and verify
// that its copied owner/request cannot resurrect state released by Photo exit.
#include "../src/body_pose_runtime.hpp"
#include "../src/native_player_placement.hpp"
#include "../src/native_photo_callback.hpp"
#include "../src/cinematic_rewind_attachments.hpp"
#include "native_cloth_seek_fixture.hpp"
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>

namespace
{
std::atomic<unsigned> checks{0};
void check(bool condition,const char *message)
{
    ++checks;
    if(!condition){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}
}
using namespace std::chrono_literals;
using PhotoScope=native_photo_callback::Scope;
using PhotoKind=native_photo_callback::Kind;

// An optional latch returns the authorization observed immediately BEFORE the
// test revokes it. This models exit starting just after a real boolean check;
// it does not extend native authorization or bypass the next required check.
struct CheckLatch
{
    unsigned block_call=0;
    std::promise<void> reached,continue_check;
    std::future<void> ready=reached.get_future(),proceed=continue_check.get_future();
};
CheckLatch *latch=nullptr;
std::atomic<unsigned> guard_calls{0};
bool publication_allowed()
{
    const bool allowed=native_photo_callback::authorized();
    const auto call=++guard_calls;
    if(latch&&call==latch->block_call)
    {
        latch->reached.set_value();
        check(latch->proceed.wait_for(2s)==std::future_status::ready,"test authorization latch released");
    }
    return allowed;
}
template<class Function>void blocked_publication(SRWLOCK &gate,Function publish,unsigned early_checks=0,
                                                 bool hold_shared=false)
{
    guard_calls=0;
    if(hold_shared)AcquireSRWLockShared(&gate);else AcquireSRWLockExclusive(&gate);
    std::promise<void> scoped;
    auto ready=scoped.get_future();
    auto work=std::async(std::launch::async,[&]
    {
        PhotoScope scope(PhotoKind::update);
        check(bool(scope),"waiting publisher obtains its own Photo callback scope");
        scoped.set_value();publish();
    });
    check(ready.wait_for(2s)==std::future_status::ready,"waiting publisher started");
    const auto deadline=std::chrono::steady_clock::now()+2s;
    while(guard_calls<early_checks&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    check(work.wait_for(30ms)==std::future_status::timeout,"publication waits at its existing consumer barrier");
    check(guard_calls==early_checks,"no post-barrier authorization check ran before acquiring its lock");
    {
        native_photo_callback::ExitFence exit;
        if(hold_shared)ReleaseSRWLockShared(&gate);else ReleaseSRWLockExclusive(&gate);
        check(work.wait_for(2s)==std::future_status::ready,"revoked publisher unwinds without an Action/barrier deadlock");
        work.get();
    }
    check(guard_calls==early_checks+1,"publisher rechecked its revoked scope after the wait");
}
}

// Friends expose only fixture setup and the existing gates/fast-path state.
// They do not provide a second implementation of synchronization or release.
namespace body_pose
{
struct PublicationTestAccess
{
    static void prepare(Runtime &r){r.installed_=true;r.pending_=123;}
    static SRWLOCK &gate(Runtime &r){return r.lock_;}
    static bool unchanged(const Runtime &r){return r.pending_==123&&!r.frozen_&&r.selected_==-1&&!r.observed_owner_.player;}
};
}
namespace eye_gaze
{
struct PublicationTestAccess
{
    static void prepare(Runtime &r){r.installed_=true;r.pending_=123;}
    static SRWLOCK &gate(Runtime &r){return r.gate_;}
    static bool unchanged(const Runtime &r){return r.pending_==123&&!r.frozen_&&!r.enabled_&&!r.owner_.data;}
};
}
namespace expression_pose
{
struct PublicationTestAccess
{
    static void prepare(Runtime &r){r.installed_=true;r.pending_=123;}
    static SRWLOCK &gate(Runtime &r){return r.gate_;}
    static bool unchanged(const Runtime &r){return r.pending_==123&&!r.frozen_&&r.selected_==-1&&!r.owner_.data;}
};
}
namespace cloth_pose
{
struct PublicationTestAccess
{
    static SRWLOCK &gate(Runtime &r){return r.lock_;}
    static SRWLOCK &stepper_gate(Runtime &r){return StepperTestAccess::gate(r.stepper_);}
    static bool clear(const Runtime &r)
    {return !r.root_pointer_&&!r.hierarchy_pointer_&&!r.owner_.player&&r.pose_==-1&&r.native_.status.state==Runtime::NativeSeekState::idle;}
    static bool early_clear(const Runtime &r){return !r.root_pointer_&&!r.hierarchy_pointer_;}
    static bool deferred(const Runtime &r){return StepperTestAccess::deferred(r.stepper_);}
};
}
namespace native_player_placement
{
struct PublicationTestAccess
{
    static void prepare(Runtime &r){r.ready_=true;}
    static SRWLOCK &gate(Runtime &r){return r.gate_;}
    static SRWLOCK &cancellation_gate(Runtime &r){return native_character_refresh::RuntimeTestAccess::gate(r.refresh_);}
    static bool unchanged(const Runtime &r){return !r.owner_.player&&!r.epoch_&&!r.available_;}
};
}

int main()
{
    const eye_gaze::OwnerIdentity face{0x20000,0x30000,0x40000,7};
    auto body=std::make_unique<body_pose::Runtime>();
    body_pose::PublicationTestAccess::prepare(*body);
    blocked_publication(body_pose::PublicationTestAccess::gate(*body),[&]{body->synchronize(&publication_allowed);});
    check(body_pose::PublicationTestAccess::unchanged(*body),"revoked body publisher preserves pending request and released owner");

    auto gaze=std::make_unique<eye_gaze::Runtime>();
    eye_gaze::PublicationTestAccess::prepare(*gaze);
    blocked_publication(eye_gaze::PublicationTestAccess::gate(*gaze),[&]{gaze->synchronize(true,face,&publication_allowed);});
    check(eye_gaze::PublicationTestAccess::unchanged(*gaze),"revoked gaze publisher cannot consume intent or restore old face owner");
    auto expression=std::make_unique<expression_pose::Runtime>();
    expression_pose::PublicationTestAccess::prepare(*expression);
    blocked_publication(expression_pose::PublicationTestAccess::gate(*expression),[&]{expression->synchronize(true,face,&publication_allowed);});
    check(expression_pose::PublicationTestAccess::unchanged(*expression),"revoked expression publisher preserves request and released selection");

    auto fixture=std::make_unique<native_cloth_test::Fixture>();
    auto cloth=std::make_unique<cloth_pose::Runtime>();
    check(cloth->initialize(fixture->base),"one isolated cloth observer initialized");
    cloth_pose::NativeSeekTestAccess::install(*cloth);
    const auto owner=fixture->owner;
    blocked_publication(cloth_pose::PublicationTestAccess::gate(*cloth),[&]{cloth->synchronize(true,owner,7,2,&publication_allowed);});
    check(cloth_pose::PublicationTestAccess::clear(*cloth),"revoked cloth publisher leaves all owner and fast-path fields released");
    blocked_publication(cloth_pose::PublicationTestAccess::gate(*cloth),[&]{cloth->synchronize_edit(10,true,&publication_allowed);},1);
    check(!cloth_pose::PublicationTestAccess::deferred(*cloth),"revoked drag publication clears its pre-wait time deferral");

    auto placement=std::make_unique<native_player_placement::Runtime>();
    native_player_placement::PublicationTestAccess::prepare(*placement);
    blocked_publication(native_player_placement::PublicationTestAccess::gate(*placement),[&]{placement->synchronize({},77,&publication_allowed);});
    check(native_player_placement::PublicationTestAccess::unchanged(*placement),"revoked placement publisher cannot restore availability or epoch");
    blocked_publication(native_player_placement::PublicationTestAccess::cancellation_gate(*placement),
        [&]{placement->synchronize({},77,&publication_allowed);},1);
    check(guard_calls==2&&native_player_placement::PublicationTestAccess::unchanged(*placement),
          "placement rechecks after dropping its gate for cancellation");

    void *client=reinterpret_cast<void *>(0x98765);
    blocked_publication(cloth_pose::PublicationTestAccess::gate(*cloth),[&]
    {check(!cloth->arm_native_seek(owner,client,7,9,&publication_allowed),"revoked native arm refuses first publication");});
    // A shared hold permits the initial installed-state snapshot, but blocks
    // the later exclusive stepper release at the actual cancellation barrier.
    blocked_publication(cloth_pose::PublicationTestAccess::stepper_gate(*cloth),[&]
    {check(!cloth->arm_native_seek(owner,client,7,9,&publication_allowed),"revoked native arm refuses post-stepper publication");},1,true);
    check(guard_calls==2&&cloth_pose::PublicationTestAccess::clear(*cloth),"native re-arm cannot survive its release barrier revocation");

    // The old publisher held the cloth lock before exit's early fast-path clear.
    // It may finish the publication it already authorized; release must clear
    // those last stores again after obtaining the same lock.
    {
        cloth->synchronize(true,owner,7,2,nullptr);
        CheckLatch paused;paused.block_call=1;latch=&paused;guard_calls=0;
        auto publish=std::async(std::launch::async,[&]
        {PhotoScope scope(PhotoKind::update);check(bool(scope),"old cloth publisher authorized");cloth->synchronize(true,owner,8,3,&publication_allowed);});
        check(paused.ready.wait_for(2s)==std::future_status::ready,"old cloth publisher holds publication lock");
        {
            native_photo_callback::ExitFence exit;
            auto release=std::async(std::launch::async,[&]{cloth->release();});
            const auto deadline=std::chrono::steady_clock::now()+2s;
            while(!cloth_pose::PublicationTestAccess::early_clear(*cloth)&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
            check(cloth_pose::PublicationTestAccess::early_clear(*cloth),"exit rejects fast paths before waiting on old publisher");
            check(release.wait_for(30ms)==std::future_status::timeout,"exit is waiting at the old publisher's cloth gate");
            paused.continue_check.set_value();
            check(publish.wait_for(2s)==std::future_status::ready&&release.wait_for(2s)==std::future_status::ready,"publisher and release drain without nested Action");
            publish.get();release.get();
        }
        latch=nullptr;
        check(cloth_pose::PublicationTestAccess::clear(*cloth),"release clears fast-path stores published after its early zeros");
    }
    // Exit finishes after the drag's early authorization, but before its early
    // atomic deferral store. The post-lock check must undo that stale store.
    {
        CheckLatch paused;paused.block_call=1;latch=&paused;guard_calls=0;
        auto publish=std::async(std::launch::async,[&]
        {PhotoScope scope(PhotoKind::update);check(bool(scope),"late drag publisher authorized");cloth->synchronize_edit(20,true,&publication_allowed);});
        check(paused.ready.wait_for(2s)==std::future_status::ready,"drag observed authorization before exit");
        {
            native_photo_callback::ExitFence exit;cloth->release();
            paused.continue_check.set_value();
            check(publish.wait_for(2s)==std::future_status::ready,"late drag unwinds after completed release");publish.get();
        }
        latch=nullptr;
        check(guard_calls==2&&!cloth_pose::PublicationTestAccess::deferred(*cloth)&&cloth_pose::PublicationTestAccess::clear(*cloth),
              "completed exit cannot leave a stale drag deferral enabled");
    }
    // Current callbacks still publish ordinary eligible face/cloth state. This
    // uses the host's actual check, not the explicit-null core fixture seam.
    {
        PhotoScope scope(PhotoKind::update);check(bool(scope),"new Photo callback works after all forced exits");
        gaze->synchronize(true,face,&native_photo_callback::authorized);
        expression->synchronize(true,face,&native_photo_callback::authorized);
        cloth->synchronize(true,owner,30,1,&native_photo_callback::authorized);
        check(gaze->snapshot().frozen&&expression->snapshot().frozen&&cloth->snapshot().active,
              "fresh authorized publication retains ordinary face and cloth behavior");
    }
    gaze->release();expression->release();cloth->release();
    std::printf("Consumer publication: %u scoped lock, exit, pending intent and stale deferral checks PASS.\n",checks.load());
}
