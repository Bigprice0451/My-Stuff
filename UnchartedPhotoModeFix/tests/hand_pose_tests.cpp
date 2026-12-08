#include "../src/pose_editor.hpp"
#include "../src/body_pose_library.generated.hpp"
#include "../src/native_body_source.generated.hpp"
#include <cstdio>
#include <cstdlib>

namespace pe=pose_editor;
static bool same(const pe::Joints &a,const pe::Joints &b){return std::memcmp(a.data(),b.data(),sizeof(a))==0;}
static unsigned checks=0;
#define CHECK(v) do{++checks;if(!(v)){std::fprintf(stderr,"Hand pose failure at %d: %s\n",__LINE__,#v);std::exit(1);}}while(false)
static pe::Joints copy(const pe::Workspace &work)
{
    const auto view=work.snapshot();const auto *pose=work.effective_descriptor(view.session);CHECK(pose);
    pe::Joints joints{};std::memcpy(joints.data(),pose->joints,sizeof(joints));return joints;
}
int main()
{
    // Native-bind fingertip geometry must mirror across the body, including
    // thumb opposition. Previously right-thumb spread failed this invariant.
    for(std::size_t preset=0;preset<hand_poses::presets.size();++preset)
    {
        pe::Workspace work;
        CHECK(work.synchronize({30,native_body::pose_index},&native_body::source,eye_gaze::identity(),native_body::source_id));
        CHECK(work.apply_hand_pose(work.snapshot().token(),hand_poses::Side::both,preset));
        const auto joints=copy(work);
        for(unsigned finger=0;finger<5;++finger)
        {
            pe::Vec3 left{},right{};
            CHECK(pe::handle_point(joints,static_cast<pe::Handle>(pe::limb_handle_count+finger),left));
            CHECK(pe::handle_point(joints,static_cast<pe::Handle>(pe::limb_handle_count+5+finger),right));
            CHECK(std::abs(left.x+right.x)<.0001f&&std::abs(left.y-right.y)<.0001f&&std::abs(left.z-right.z)<.0001f);
        }
    }
    for(auto side:{hand_poses::Side::left,hand_poses::Side::right,hand_poses::Side::both})
    for(std::size_t preset=0;preset<hand_poses::presets.size();++preset)
    {
        pe::Workspace work;
        CHECK(work.synchronize({10,0},body_pose::library::entries[0].descriptor,eye_gaze::identity(),pe::rig::source_ids[0]));
        const auto before=copy(work);const auto stale=work.snapshot().token();
        if(!work.apply_hand_pose(stale,side,preset))
        {
            const auto state=work.snapshot();
            std::fprintf(stderr,"Preset %s side %u status %u joint %u axis %u\n",hand_poses::presets[preset].id,
                static_cast<unsigned>(side),static_cast<unsigned>(state.edit_status),state.limited_input,state.limited_axis);
            CHECK(false);
        }
        const auto after=copy(work);CHECK(work.snapshot().undo_depth==1);
        std::array<bool,body_pose::joint_count> selected{};
        for(unsigned hand=0;hand<2;++hand)if(hand_poses::selected(side,hand))
            for(unsigned finger=0;finger<5;++finger)
            {
                const auto &group=pe::rig::finger_groups[hand*5+finger];
                for(unsigned j=0;j<group.count;++j)selected[group.inputs[j]]=true;
            }
        for(unsigned joint=0;joint<after.size();++joint)
            for(unsigned value=0;value<12;++value)
                if(!selected[joint]||value<4||value>7)CHECK(after[joint].values[value]==before[joint].values[value]);
        CHECK(!work.apply_hand_pose(stale,side,preset));CHECK(same(copy(work),after));
        CHECK(!work.apply_hand_pose(work.snapshot().token(),static_cast<hand_poses::Side>(3),preset));CHECK(same(copy(work),after));
        CHECK(!work.apply_hand_pose(work.snapshot().token(),side,hand_poses::presets.size()));CHECK(same(copy(work),after));
        CHECK(work.apply_hand_pose(work.snapshot().token(),side,preset,true));CHECK(same(copy(work),before));
        CHECK(work.undo(work.snapshot().token()));CHECK(same(copy(work),after));
        CHECK(work.undo(work.snapshot().token()));CHECK(same(copy(work),before));
        // A fingertip lock refuses the entire change, including the other hand.
        const auto finger=side==hand_poses::Side::right?5u:0u;
        CHECK(work.set_pin(work.snapshot().token(),static_cast<pe::Handle>(pe::limb_handle_count+finger),true));
        const auto locked=copy(work);CHECK(!work.apply_hand_pose(work.snapshot().token(),side,4));CHECK(same(copy(work),locked));
    }
    for(unsigned hand=0;hand<2;++hand)
    {
        pe::Workspace work;
        CHECK(work.synchronize({20,0},body_pose::library::entries[0].descriptor,eye_gaze::identity(),pe::rig::source_ids[0],nullptr,false));
        CHECK(work.apply_hand_pose(work.status_snapshot().token(),hand_poses::Side::both,4));
        CHECK(work.set_hand_pose_lock(work.status_snapshot().token(),hand,true));
        const auto locks=work.hand_pose_locks();
        CHECK(locks.enabled[hand]&&!locks.enabled[1-hand]);
        // Full-body reset, Undo and another hand preset cannot alter the lock.
        CHECK(work.reset(work.status_snapshot().token()));CHECK(locks.matches(copy(work)));
        CHECK(work.undo(work.status_snapshot().token()));CHECK(locks.matches(copy(work)));
        CHECK(work.apply_hand_pose(work.status_snapshot().token(),hand_poses::Side::both,1));
        CHECK(locks.matches(copy(work)));
        auto finger_input=pe::rig::finger_groups[hand*5+1].inputs[1];
        const auto before_rotation=copy(work);
        CHECK(!work.rotate_joint(work.status_snapshot().token(),finger_input,0,5));
        CHECK(same(before_rotation,copy(work)));
        for(unsigned pose=1;pose<12;++pose)
        {
            work.release();
            auto root=eye_gaze::identity();root.values[12]=3;root.values[13]=2;
            CHECK(work.synchronize({20,static_cast<int>(pose)},body_pose::library::entries[pose].descriptor,root,
                pe::rig::source_ids[pose],nullptr,false,nullptr,&locks));
            auto expected=pe::Joints{};
            std::memcpy(expected.data(),body_pose::library::entries[pose].descriptor->joints,sizeof(expected));
            locks.apply(expected);
            CHECK(same(copy(work),expected));CHECK(locks.matches(copy(work)));
            // Import an unrelated saved gesture on this body. Only unlocked
            // fingers may take its rotations; every other source byte agrees.
            pe::Workspace saved;
            CHECK(saved.synchronize({20,static_cast<int>(pose)},body_pose::library::entries[pose].descriptor,root,
                pe::rig::source_ids[pose],nullptr,false));
            CHECK(saved.apply_hand_pose(saved.status_snapshot().token(),hand_poses::Side::both,8));
            pe::Record record;
            CHECK(saved.export_record(saved.status_snapshot().token(),"Other pose",true,record));
            CHECK(work.import_record(work.status_snapshot().token(),record));
            expected=copy(saved);locks.apply(expected);
            CHECK(same(copy(work),expected));CHECK(work.status_snapshot().hand_locked[hand]);
            CHECK(work.undo(work.status_snapshot().token()));CHECK(locks.matches(copy(work)));
        }
        CHECK(work.set_hand_pose_lock(work.status_snapshot().token(),hand,false));
        CHECK(work.apply_hand_pose(work.status_snapshot().token(),hand_poses::Side::both,1));
        CHECK(!locks.matches(copy(work)));
        CHECK(work.set_hand_pose_lock(work.status_snapshot().token(),hand,true));
        work.release();CHECK((work.hand_pose_locks().enabled==std::array<bool,2>{}));
    }
    std::printf("PASS: %u hand-partial scope, shape-lock retention, reset, undo, limits and stale-session checks\n",checks);
}
