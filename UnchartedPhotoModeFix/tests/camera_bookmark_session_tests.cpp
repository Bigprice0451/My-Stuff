#include "../src/camera_bookmark_session.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>

using namespace camera_bookmarks;
static unsigned checks=0;
static void require(bool value,const char *message)
{
    ++checks;
    if (!value) { std::fprintf(stderr,"FAIL: %s\n",message); std::exit(1); }
}
int main()
{
    Session session;
    Session::Context first{"tll:level-set:rural",0x10000,0x20000,0x30000,3,0};
    Session::Context second=first; second.level_key="tll:level-set:city";
    Transform moving{{1,2,3},{0,0,0,1},60,12};
    View view{1,first.level_key,"Portrait",{{8,9,10},{0,0,0,1},45,-20}};
    require(!session.snapshot().available,"outside Photo has no camera session");
    require(!session.request_restore(view,session.snapshot().epoch),"outside Photo restore rejected");
    session.observe(true,first);
    auto snapshot=session.snapshot();
    require(snapshot.available && !snapshot.has_camera,"native context alone does not invent a camera");
    require(!session.request_restore(view,snapshot.epoch),"no unobserved transform restoration");
    session.publish(first,moving);
    snapshot=session.snapshot();
    require(snapshot.has_camera && snapshot.camera.position==moving.position,"camera captured in exact level");
    session.publish(first,moving,false);
    require(!session.snapshot().lens_settled && session.snapshot().has_camera,"moving lens prevents exact save without blocking restore");
    session.publish(first,moving,true);
    require(session.request_restore(view,snapshot.epoch),"named same-level view queued");
    int calls=0;
    require(session.apply_pending(true,first,[&](const Transform &v) { ++calls; return v.position==view.transform.position; }),"queued view applied exactly");
    require(calls==1 && session.snapshot().last_restored_id==view.id && session.snapshot().restore_status==2,"restore acknowledgement");
    require(!session.apply_pending(true,first,[&](const Transform &) { ++calls; return true; }) && calls==1,"restore is consumed once");
    require(session.choose_gaze(view,snapshot.epoch),"fixed named gaze selected independently");
    require(session.gaze_position(moving.position)==view.transform.position,"gaze stays at named camera as viewpoint moves");
    require(session.choose_gaze(std::nullopt,snapshot.epoch),"current-camera gaze selectable");
    require(session.gaze_position(moving.position)==moving.position,"moving camera tracked");
    require(session.choose_gaze(view,snapshot.epoch),"named gaze reselected");
    auto edited=view; edited.name="Renamed"; edited.transform.position[0]=25;
    session.changed_view(view.id,edited);
    require(session.snapshot().gaze_name=="Renamed" && session.gaze_position(moving.position)[0]==25,"rename/update refreshes target copy");
    session.changed_view(view.id,std::nullopt);
    require(session.snapshot().gaze_id==0 && session.gaze_position(moving.position)==moving.position,"deletion falls back to current camera");

    require(session.request_restore(view,snapshot.epoch),"queue before resource replacement");
    auto replaced=first; replaced.level_set+=16;
    require(!session.apply_pending(true,replaced,[&](const Transform &) { ++calls; return true; }),"same-name replacement invalidates command");
    require(session.snapshot().epoch!=snapshot.epoch && !session.snapshot().has_camera,"new instance needs fresh capture");
    session.publish(replaced,moving);
    require(!session.request_restore(view,snapshot.epoch),"old UI epoch rejected");
    snapshot=session.snapshot();
    require(session.request_restore(view,snapshot.epoch),"new instance can use persisted same-level view");
    session.observe(true,second);
    require(!session.apply_pending(true,second,[&](const Transform &) { ++calls; return true; }),"another level cannot consume queued transform");
    session.publish(second,moving);
    require(!session.request_restore(view,session.snapshot().epoch),"wrong-level saved camera rejected");
    session.observe(false,{});
    require(!session.snapshot().available && !session.snapshot().has_camera,"Photo exit clears camera and commands");

    session.observe(true,first); session.publish(first,moving); snapshot=session.snapshot();
    auto bad=view; bad.transform.quaternion={0,0,0,0};
    require(!session.request_restore(bad,snapshot.epoch),"invalid quaternion cannot cross UI boundary");
    bad=view; bad.transform.position[0]=NAN;
    require(!session.choose_gaze(bad,snapshot.epoch),"invalid gaze target rejected");
    auto invalid=moving; invalid.fov_degrees=NAN;
    session.publish(first,invalid);
    require(!session.snapshot().has_camera,"invalid current lens suppresses stale save");
    session.publish(first,moving);
    require(session.request_restore(view,snapshot.epoch),"queue valid view before native guard failure");
    require(!session.apply_pending(true,first,[&](const Transform &) { return false; }),"native rejection leaves view unapplied");
    require(session.snapshot().restore_status==-1 && session.snapshot().last_restored_id==0,"native rejection visible");
    require(session.request_restore(view,snapshot.epoch),"queue before file reload");
    session.reloaded();
    require(!session.apply_pending(true,first,[&](const Transform &) { ++calls; return true; }),"reload cancels copied stale command");
    require(!session.request_restore(view,snapshot.epoch),"pre-reload UI request rejected");
    snapshot=session.snapshot();
    require(session.request_restore(view,snapshot.epoch),"reload retains current transform availability");

    // UI mutations serialize with a bounded native commit, without involving
    // the Store or any filesystem operation on the game-update thread.
    std::promise<void> entered,finish;
    auto finish_signal=finish.get_future().share();
    auto apply=std::async(std::launch::async,[&] {
        return session.apply_pending(true,first,[&](const Transform &) {
            entered.set_value(); finish_signal.wait(); return true;
        });
    });
    entered.get_future().wait();
    auto exit=std::async(std::launch::async,[&] { session.observe(false,{}); });
    require(exit.wait_for(std::chrono::milliseconds(20))==std::future_status::timeout,"session exit waits for complete camera commit");
    finish.set_value(); require(apply.get(),"native transaction completed"); exit.get();
    require(!session.snapshot().available,"exit then invalidates all state");
    require(calls==1,"all invalidation branches avoided native writes");
    Session eyes;eyes.observe(true,first);eyes.publish(first,moving);
    auto epoch=eyes.snapshot().epoch;
    auto right=view;right.id=2;right.name="Right portrait";right.transform.position={-8,5,9};
    require(eyes.choose_gaze(view,epoch),"linked eyes select named camera");
    require(eyes.gaze_positions(moving.position)==std::array{view.transform.position,view.transform.position},"linked targets match");
    require(!eyes.choose_gaze(right,epoch,1),"right-only selection requires separate mode");
    require(eyes.separate_eyes(true,epoch),"separate eyes enabled");
    require(eyes.choose_gaze(right,epoch,1),"right eye accepts its own camera");
    require(eyes.gaze_positions(moving.position)==std::array{view.transform.position,right.transform.position},"anatomical left/right target order");
    require(eyes.choose_gaze(std::nullopt,epoch),"left can follow moving camera independently");
    require(eyes.gaze_positions(moving.position)==std::array{moving.position,right.transform.position},"right remains fixed as left follows camera");
    auto right_edit=right;right_edit.name="Right renamed";right_edit.transform.position[2]=17;
    eyes.changed_view(right.id,right_edit);
    require(eyes.snapshot().right_gaze_name==right_edit.name&&eyes.gaze_positions(moving.position)[1]==right_edit.transform.position,"right target rename/update propagated");
    eyes.changed_view(right.id,std::nullopt);
    require(!eyes.snapshot().right_gaze_id&&eyes.gaze_positions(moving.position)[1]==moving.position,"deleted right target follows moving camera");
    require(eyes.choose_gaze(view,epoch)&&eyes.choose_gaze(right,epoch,1),"restore distinct named targets");
    eyes.reloaded();
    require(!eyes.choose_gaze(right,epoch,1)&&!eyes.separate_eyes(false,epoch),"stale separate-eye controls rejected after reload");
    epoch=eyes.snapshot().epoch;
    require(eyes.separate_eyes(false,epoch),"link eyes again");
    require(eyes.gaze_positions(moving.position)==std::array{view.transform.position,view.transform.position},"linking uses left selection for both eyes");
    require(!eyes.choose_gaze(right,epoch,2),"invalid eye index rejected");
    eyes.observe(true,second);eyes.publish(second,moving);
    require(!eyes.snapshot().separate_eyes&&!eyes.snapshot().gaze_id&&!eyes.snapshot().right_gaze_id,"level change clears both targets");
    std::printf("Camera session: %u checks passed (level/epoch guards, coherent restore, gaze targets, reload and exit).\n",checks);
}
