#include "../src/hand_pose_workflow.hpp"
#include <cstdio>
#include <cstdlib>

static unsigned checks=0;
#define CHECK(v) do{++checks;if(!(v)){std::fprintf(stderr,"Hand workflow failure at %d: %s\n",__LINE__,#v);std::exit(1);}}while(false)
struct Runtime
{
    enum class UserPoseState{none,queued,applied,rejected};
    struct Body{bool installed=true,frozen=true;int selected=-1;std::uint32_t epoch=7;} body;
    struct Receipt{std::uint64_t serial=0,revision=4;UserPoseState state=UserPoseState::none;unsigned segments=0;} receipt;
    native_body::CaptureSnapshot capture;
    pose_editor::StatusSnapshot editor;
    bool capture_ok=true,queue_ok=true;
    unsigned requests=0,queues=0,applies=0,cancels=0;
    hand_poses::Side side=hand_poses::Side::both;
    std::size_t preset=0;
    Body snapshot(){return body;}
    pose_editor::StatusSnapshot editor_status(){return editor;}
    auto game_pose_capture(){return capture;}
    auto user_pose_receipt(){return receipt;}
    bool request_game_pose_capture(std::uint32_t epoch)
    {++requests;capture.epoch=epoch;capture.request=15;capture.state=native_body::CaptureState::queued;return capture_ok;}
    bool request_user_pose(std::size_t index,const pose_editor::Record &record,std::uint32_t epoch,
                           std::uint64_t deadline,std::uint64_t *serial,const pose_editor::CommandToken *expected)
    {
        ++queues;CHECK(index==native_body::pose_index);CHECK(epoch==body.epoch);CHECK(deadline==3100);
        CHECK(expected->session.epoch==body.epoch);CHECK(expected->session.pose==-1);CHECK(expected->revision==0);
        CHECK(record.custom);CHECK(record.source.id==native_body::source_id);
        CHECK(std::memcmp(record.owned.data(),capture.joints.data(),sizeof(capture.joints))==0);
        if(!queue_ok)return false;
        *serial=24;receipt.serial=24;receipt.state=UserPoseState::queued;return true;
    }
    void cancel_user_pose(std::uint64_t serial){++cancels;CHECK(serial==24);}
    bool apply_hand_pose(pose_editor::CommandToken token,hand_poses::Side value,std::size_t shape,bool=false)
    {CHECK(token.session.epoch==body.epoch);CHECK(token.revision==editor.revision);++applies;side=value;preset=shape;return true;}
    void complete_capture(){capture.state=native_body::CaptureState::complete;capture.segments=5;}
    void consume(unsigned segments=5)
    {
        receipt.state=UserPoseState::applied;receipt.segments=segments;body.selected=native_body::pose_index;
        editor.available=true;editor.session={body.epoch,native_body::pose_index};editor.revision=receipt.revision;
    }
};
int main()
{
    for(unsigned side=0;side<3;++side)
    {
        Runtime r;hand_poses::Workflow w;
        w.start(r,static_cast<hand_poses::Side>(side),8,100);CHECK(w.busy());CHECK(r.requests==1);
        w.start(r,hand_poses::Side::both,0,101);CHECK(r.requests==1);
        w.tick(r,102);CHECK(r.queues==0);CHECK(r.applies==0);
        r.capture.state=native_body::CaptureState::collecting;w.tick(r,103);CHECK(r.queues==0);
        r.complete_capture();w.tick(r,104);CHECK(r.queues==1);CHECK(r.applies==0);
        r.consume(1);w.tick(r,105);CHECK(r.applies==0);CHECK(w.busy());
        r.consume();w.tick(r,106);CHECK(r.applies==1);CHECK(!w.busy());
        CHECK(r.side==static_cast<hand_poses::Side>(side));CHECK(r.preset==8);
        w.tick(r,107);CHECK(r.applies==1);
    }
    // Every interrupted phase is abandoned, never applied to a later actor or edit.
    for(unsigned issue=0;issue<13;++issue)
    {
        Runtime r;hand_poses::Workflow w;w.start(r,hand_poses::Side::left,4,100);
        if(issue>=6){r.complete_capture();w.tick(r,101);CHECK(r.queues==1);}
        switch(issue)
        {
            case 0:r.body.frozen=false;break;
            case 1:++r.body.epoch;break;
            case 2:++r.capture.request;break;
            case 3:r.body.selected=0;break;
            case 4:r.capture.state=native_body::CaptureState::incomplete;break;
            case 5:r.complete_capture();r.capture.segments=1;break;
            case 6:r.body.frozen=false;break;
            case 7:++r.body.epoch;break;
            case 8:r.receipt.state=Runtime::UserPoseState::rejected;break;
            case 9:++r.receipt.serial;break;
            case 10:r.consume();++r.editor.revision;break;
            case 11:r.consume();r.editor.session.pose=0;break;
            case 12:r.body.installed=false;break;
        }
        w.tick(r,102);CHECK(!w.busy());CHECK(r.applies==0);
        w.tick(r,103);CHECK(r.applies==0);
    }
    for(bool queued:{false,true})
    {
        Runtime r;hand_poses::Workflow w;w.start(r,hand_poses::Side::both,2,100);
        if(queued){r.complete_capture();w.tick(r,101);}
        w.tick(r,3100);CHECK(!w.busy());CHECK(r.applies==0);CHECK(r.cancels==(queued?1u:0u));
    }
    for(bool success:{false,true})
    {
        Runtime r;hand_poses::Workflow w;r.queue_ok=success;
        w.start(r,hand_poses::Side::both,2,100);r.complete_capture();w.tick(r,101);w.cancel(r);
        CHECK(!w.busy());CHECK(r.applies==0);CHECK(r.cancels==(success?1u:0u));
    }
    Runtime r;hand_poses::Workflow w;r.editor.available=true;r.body.selected=0;r.editor.session={7,0};r.editor.revision=3;
    w.start(r,hand_poses::Side::right,8,100);CHECK(r.applies==1);CHECK(r.requests==0);CHECK(!w.busy());
    r.body.frozen=false;w.start(r,hand_poses::Side::left,8,100);CHECK(r.applies==1);
    std::printf("PASS: %u hand capture, cancellation and consumed-frame lifecycle checks\n",checks);
}
