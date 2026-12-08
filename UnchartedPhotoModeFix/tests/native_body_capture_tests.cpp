#include "../src/native_body_capture.hpp"
#include "../src/native_body_export_identity.hpp"
#include <cstdio>
#include <fstream>
#include <memory>

unsigned checks=0;
void check(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}

int main(int argc,char **argv)
{
    native_body::Capture capture;
    check(!capture.request(1),"capture unavailable outside a frozen game");
    capture.update(true,7);
    check(!capture.request(6)&&capture.request(7),"only current epoch queues capture");
    capture.update(true,7);
    auto native=native_body::bind_joints;
    // A deliberately asymmetric seated/hand pose plus real branch offsets.
    for(const auto &spec:std::array<std::pair<std::string_view,float>,5>{{{"hip",-12},{"l_thigh",-67},{"l_shin",85},{"r_thigh",-44},{"l_index1",22}}})
    {
        for(const auto &control:pose_editor::rig::rotation_controls)
            if(control.supported&&control.source_name==spec.first)
                pose_editor::rotation(native[control.input],pose_editor::joint_rotation::to_native(control,{spec.second,0,0}));
    }
    for(const auto &control:pose_editor::rig::rotation_controls)if(std::string_view(control.source_name)=="hip")native[control.input].values[9]-=.22f;
    pose_editor::scale(native[49],1.25f);
    auto observe=[&](unsigned segment,std::uint64_t frame=1234)
    {
        const auto &group=expression_pose::layout::segments[segment];
        std::array<body_pose::JointParams,205> values{};
        std::copy_n(native.begin()+group.direct_start,group.direct_count,values.begin());
        return capture.observe(7,segment,frame,{values.data(),group.named_count});
    };
    check(observe(2)&&observe(0),"fingers/body may complete in either worker order");
    check(capture.snapshot().state==native_body::CaptureState::collecting,"no early publish before next Photo boundary");
    capture.update(true,7);const auto saved=capture.snapshot();
    check(saved.state==native_body::CaptureState::complete&&saved.segments==5,"full body and fingers complete");
    for(unsigned i=0;i<70;++i)
        check(!std::memcmp(&saved.joints[i],&native[pose_editor::rig::owned_inputs[i]],sizeof(body_pose::JointParams)),"owned native transforms remain exact");
    check(saved.scales[0]==1.25f&&saved.scales[1]==1,"independent visible breast scales captured");
    // Real native output uses affine W=1; SIMD scratch can also leave NaN
    // in unused padding. Neither is pose data. Records canonicalize only those
    // lanes, preserving every actual rotation/translation/scale component.
    check(capture.request(7),"queue native padding fixture");capture.update(true,7);
    const auto clean_native=native;
    for(const auto input:pose_editor::rig::owned_inputs)
    {native[input].values[3]=NAN;native[input].values[11]=1;}
    check(observe(0)&&observe(2),"native padding does not reject a frozen pose");
    capture.update(true,7);
    const auto padded=capture.snapshot();
    check(padded.state==native_body::CaptureState::complete,"native padding capture completes");
    for(unsigned i=0;i<70;++i)
        check(!std::memcmp(&padded.joints[i],&saved.joints[i],sizeof(body_pose::JointParams)),"only unused padding canonicalized");
    native=clean_native;
    check(capture.request(7),"queue invalid real component");capture.update(true,7);
    native[3].values[9]=NAN;
    check(!observe(0)&&capture.snapshot().state==native_body::CaptureState::invalid_data,"invalid actual translation remains rejected");
    native=clean_native;
    check(capture.request(7),"second capture queued");capture.update(true,7);
    check(observe(0)&&!observe(2,2222),"frames cannot be mixed");
    check(capture.snapshot().state==native_body::CaptureState::invalid_data,"mixed output rejects capture");
    check(capture.request(7),"capture may recover after rejection");capture.update(true,7);check(observe(0),"base only");capture.update(true,7);
    check(capture.snapshot().state==native_body::CaptureState::incomplete,"missing fingers are not invented");
    capture.request(7);capture.update(true,7);check(observe(0)&&!observe(0),"duplicate segments rejected");
    capture.request(7);capture.update(true,7);capture.update(false,7);
    check(!observe(2)&&capture.snapshot().state==native_body::CaptureState::invalidated,"thaw prevents a late capture");
    capture.update(true,8);check(!capture.request(7),"old owner/scene token cannot restart");

    pose_editor::Record record;
    check(pose_editor::make_source_key(native_body::source_id,native_body::source,record.source),"source fingerprints original native bind, not vendor pose");
    record.name="Cutscene seated hands fixture";record.custom=true;record.owned=saved.joints;
    record.supplemental=saved.rotations;record.supplemental_scale=saved.scales;
    const pose_editor::StoredPose entry{1,record};
    const auto encoded=pose_editor::storage_detail::encode({entry},2);
    std::vector<pose_editor::StoredPose> decoded;std::uint64_t next=0;
    check(bool(pose_editor::storage_detail::decode(encoded,decoded,next))&&decoded.size()==1,"capture roundtrips existing V3 store");
    std::string identity;
    check(native_body::export_identity(decoded[0],identity)&&identity.size()==64,"exact selected record export fingerprint");
    auto editor=std::make_unique<pose_editor::Workspace>();
    check(editor->synchronize({7,native_body::pose_index},&native_body::source,eye_gaze::identity(),native_body::source_id,nullptr,false),"native source creates independent editor");
    check(editor->import_record(editor->snapshot().token(),record),"full native translations import without modifying vendor protection");
    check(editor->adopt_native_starting_pose(editor->snapshot().token()),"capture becomes its own Reset target");
    check(editor->snapshot().available&&!editor->snapshot().modified&&editor->snapshot().undo_depth==0,"capture begins as clean editable pose");
    check(std::abs(editor->scale_view(49).percent-25)<1e-5,"captured size keeps 0 percent native-size reference");
    auto scale=editor->begin_scale_edit(editor->snapshot().token(),49);
    check(bool(scale)&&editor->update_scale_edit(scale,50)&&editor->commit_drag(scale),"native capture scale edits commit");
    check(editor->undo(editor->snapshot().token()),"native capture undo returns captured size");
    check(std::abs(editor->scale_view(49).percent-25)<1e-5,"undo captured scale exact");
    check(editor->rotate_joint(editor->snapshot().token(),pose_editor::rig::leg_groups[0].inputs[0],0,2),"native captured thigh editable");
    check(editor->reset(editor->snapshot().token()),"Reset starting native capture");
    const auto *effective=editor->effective_descriptor({7,native_body::pose_index});
    for(unsigned i=0;i<70;++i)
        check(!std::memcmp(&record.owned[i],&effective->joints[pose_editor::rig::owned_inputs[i]],sizeof(body_pose::JointParams)),"Reset retains original capture instead of bind T pose");
    pose_editor::Record again;
    check(editor->export_record(editor->snapshot().token(),"Saved again",true,again)&&again.supplemental_scale[0]==1.25f,"resaving unchanged capture retains breast scale");
    editor->release();check(!editor->import_record({{7,native_body::pose_index},0},record),"released native capture cannot be revived by a stale edit");
    if(argc==2)
    {
        const std::filesystem::path directory=argv[1];std::filesystem::create_directories(directory);
        const auto path=directory/"native-body-fixture.txt";
        check(!std::filesystem::exists(path),"fixture never overwrites earlier evidence");
        std::ofstream(path,std::ios::binary)<<encoded;
        std::ofstream(directory/"native-body-fixture.sha256")<<identity;
    }
    std::printf("Native body capture: %u checks passed. No live game or DAZ claimed.\n",checks);
}
