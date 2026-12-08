#include "../src/pose_editor.hpp"
#include "../src/body_pose_library.generated.hpp"
#include "pose_editor_rotation.fixture.hpp"
#include "character_transform.fixture.hpp"
#include "../src/pose_editor_popup_layout.hpp"
#include "../src/body_pose_base_cache.hpp"
#include "../src/pose_editor_undo_shortcut.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace pe=pose_editor;
static unsigned checks=0;
#define CHECK(value) do { ++checks;if(!(value)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#value);std::exit(1);} } while(false)
static pe::Joints copy(const body_pose::PoseDescriptor &source)
{pe::Joints value{};std::memcpy(value.data(),source.joints,sizeof(value));return value;}
static float qdot(pe::Quat a,pe::Quat b){return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;}

static void rotation_math_cases()
{
    namespace jr=pe::joint_rotation;
    unsigned supported=0;
    for(const auto &control:pe::rig::rotation_controls)supported+=control.supported;
    CHECK(supported==66);
    for(const auto &source:pe::fixture::source_rotations)
    {
        const auto *control=jr::control(source.input);CHECK(control&&control->supported);
        const auto native=jr::to_native(*control,source.degrees);
        CHECK(std::abs(qdot(native,source.native))>1-.000001f);
        jr::Angles decoded{};CHECK(jr::decode(*control,source.native,decoded,&source.degrees));
        for(unsigned axis=0;axis<3;++axis)CHECK(std::abs(decoded[axis]-source.degrees[axis])<.002);
        CHECK(jr::decode(*control,source.native,decoded));
        CHECK(std::abs(qdot(jr::to_native(*control,decoded),source.native))>1-.000001f);
    }
    // All six declared orders, both Euler representations and exact/near
    // singularities. Reference decoding must continue the same channel branch.
    for(const std::array<std::uint8_t,3> order:std::array<std::array<std::uint8_t,3>,6>{{{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}}})
    {
        auto control=pe::rig::rotation_controls[0];control.order=order;
        control.left={0,0,0,1};control.right={0,0,0,1};
        for(auto &limit:control.axes){limit.minimum=-180;limit.maximum=180;}
        for(double middle:{-125.,-90.,-89.999,0.,89.999,90.,125.})
        {
            jr::Angles angles{13,-21,34};angles[order[1]]=middle;
            const auto native=jr::to_native(control,angles);jr::Angles decoded{};
            const auto decoded_ok=jr::decode(control,native,decoded,&angles);
            if(!decoded_ok)std::fprintf(stderr,"Euler decode failed: order %u%u%u, middle %.6f\n",order[0],order[1],order[2],middle);
            CHECK(decoded_ok);
            CHECK(std::abs(qdot(jr::to_native(control,decoded),native))>1-.000001f);
            for(unsigned axis=0;axis<3;++axis)CHECK(std::abs(decoded[axis]-angles[axis])<.2);
        }
    }
    auto control=pe::rig::rotation_controls[0];
    for(auto &limit:control.axes){limit.minimum=-45;limit.maximum=45;limit.clamped=true;}
    CHECK(jr::permits(control,{0,0,0},{45,45,-45}));
    CHECK(!jr::permits(control,{0,0,0},{45.1,0,0}));
    CHECK(jr::permits(control,{50,0,0},{49,0,0}));
    CHECK(!jr::permits(control,{50,0,0},{50.001,0,0}));
    CHECK(!jr::permits(control,{50,0,0},{NAN,0,0}));
    control.axes[2].minimum=control.axes[2].maximum=0;
    CHECK(jr::permits(control,{0,0,0},{0,0,.004}));
    CHECK(!jr::permits(control,{0,0,.004},{0,0,.008})); // no cumulative tolerance creep
    jr::Angles invalid_angles{};CHECK(!jr::decode(control,{NAN,0,0,1},invalid_angles));
    unsigned finger_inputs=0;
    for(std::size_t index=0;index<pe::rig::finger_groups.size();++index)
    {
        const auto &group=pe::rig::finger_groups[index];
        CHECK(std::string_view(group.label).starts_with(index<5?"Left ":"Right "));
        CHECK(group.count==(index%5==0?3:4));
        CHECK(std::string_view(group.joint_labels[0])==(group.count==3?"Base":"Metacarpal"));
        for(unsigned joint=0;joint<group.count;++joint)
        {const auto *item=jr::control(group.inputs[joint]);CHECK(item&&item->supported);++finger_inputs;}
    }
    CHECK(finger_inputs==38);
}

static void math_and_native_cases()
{
    std::array<unsigned,4> accepted{},rejected{},bend_accepted{},bend_rejected{};
    const auto root=eye_gaze::identity();
    // Values come from the captured native pose18 (None expression, gaze off),
    // canonicalized with bindRoot*inverse(capturedRoot), not from our IK math.
    constexpr std::array<pe::Vec3,8> captured{{
        {-.124983719f,.271337589f,.057430027f},{-.196589774f,.229340687f,-.005547274f},
        {.092714110f,.117141665f,-.120191965f},{-.123849114f,.116700745f,-.024983240f},
        {-.164656555f,.344769128f,.264130732f},{-.360916099f,.364753801f,-.071525030f},
        {.060807968f,.464748619f,-.019734399f},{-.189200884f,.470581353f,.024399846f}}};
    pe::Workspace workspace;
    CHECK(workspace.synchronize({7,34},body_pose::library::entries[34].descriptor,root,"source18"));
    const auto observed=workspace.snapshot();
    for(std::size_t i=0;i<8;++i)CHECK(pe::length(pe::subtract(observed.handles[i].world,captured[i]))<3e-6f);
    for(std::size_t pose=0;pose<50;++pose)
    {
        const auto &descriptor=*body_pose::library::entries[pose].descriptor;
        const auto original=copy(descriptor);
        for(const auto &control:pe::rig::rotation_controls)if(control.supported)
        {
            pe::joint_rotation::Angles channels{};
            CHECK(pe::joint_rotation::decode(control,pe::rotation(original[control.input]),channels));
            CHECK(std::abs(qdot(pe::joint_rotation::to_native(control,channels),pe::rotation(original[control.input])))>1-.000001f);
        }
        for(std::size_t limb=0;limb<4;++limb)
        {
            auto joints=original;const auto &chain=pe::rig::chains[limb];std::array<pe::Frame,10> before{},after{};
            CHECK(pe::evaluate_chain(joints,chain,before));
            const auto upper=chain.count-3,middle=chain.count-2,end=chain.count-1;
            // Move inward within reach and slightly sideways, retaining the
            // original bend hemisphere and the wrist/ankle world orientation.
            const auto target=before[end].position*.94f+before[upper].position*.06f+pe::Vec3{.002f,.003f,-.001f};
            const auto result=pe::solve(joints,static_cast<pe::Handle>(limb),root,target);
            if(!result.accepted)
            {
                ++rejected[limb];CHECK(result.status==pe::EditStatus::rotation_limit);
                CHECK(std::memcmp(joints.data(),original.data(),sizeof(joints))==0);
                continue;
            }
            ++accepted[limb];CHECK(pe::validate_rotation_change(original,joints));
            CHECK(result.accepted&&!result.clamped&&result.target_residual_m<.00002f);
            CHECK(pe::evaluate_chain(joints,chain,after));
            CHECK(pe::length(pe::subtract(after[end].position,target))<.00002f);
            CHECK(std::abs(std::abs(qdot(before[end].orientation,after[end].orientation))-1)<.000002f);
            for(auto pair:{std::pair{upper,middle},std::pair{middle,end}})
                CHECK(std::abs(pe::length(pe::subtract(before[pair.first].position,before[pair.second].position))-
                    pe::length(pe::subtract(after[pair.first].position,after[pair.second].position)))<.000002f);
            for(std::size_t input=0;input<body_pose::joint_count;++input)
                for(std::size_t field=0;field<12;++field)
                {
                    const bool changed=(input==chain.inputs[upper]||input==chain.inputs[middle]||input==chain.inputs[end])&&field>=4&&field<8;
                    if(!changed)CHECK(std::memcmp(&original[input].values[field],&joints[input].values[field],sizeof(float))==0);
                }
            auto bend=joints;const auto pole=after[middle].position+pe::Vec3{.04f,.02f,-.03f};
            const auto bend_result=pe::solve(bend,static_cast<pe::Handle>(limb+4),root,pole);
            if(!bend_result.accepted)
            {
                ++bend_rejected[limb];CHECK(bend_result.status==pe::EditStatus::rotation_limit);
                CHECK(std::memcmp(bend.data(),joints.data(),sizeof(joints))==0);continue;
            }
            ++bend_accepted[limb];CHECK(pe::validate_rotation_change(joints,bend));
            std::array<pe::Frame,10> bent{};CHECK(pe::evaluate_chain(bend,chain,bent));
            CHECK(pe::length(pe::subtract(after[end].position,bent[end].position))<.00002f);
        }
        CHECK(std::memcmp(descriptor.joints,original.data(),sizeof(original))==0);
    }
    for(unsigned limb=0;limb<4;++limb)
    {
        CHECK(accepted[limb]>=14&&accepted[limb]+rejected[limb]==50);
        CHECK(bend_accepted[limb]>=5&&bend_accepted[limb]+bend_rejected[limb]==accepted[limb]);
    }
    pe::Vec3 output{};
    CHECK(pe::ray_plane({0,0,0},{0,0,1},{0,0,10},{0,0,1},output)&&output.z==10);
    CHECK(!pe::ray_plane({0,0,0},{1,0,0},{0,0,10},{0,0,1},output));
    CHECK(!pe::ray_plane({0,0,0},{0,0,1},{0,0,-10},{0,0,1},output));
    CHECK(!pe::ray_plane({0,0,0},{0,0,0},{0,0,10},{0,0,1},output));
    const auto &descriptor=*body_pose::library::entries[34].descriptor;
    auto joints=copy(descriptor),unchanged=joints;
    CHECK(!pe::solve(joints,pe::Handle::left_hand,root,{NAN,0,0}).accepted);
    CHECK(std::memcmp(joints.data(),unchanged.data(),sizeof(joints))==0);
    CHECK(!pe::solve(joints,pe::Handle::left_hand,root,{10,10,10}).accepted);
    CHECK(std::memcmp(joints.data(),unchanged.data(),sizeof(joints))==0);
    auto shifted=root;shifted.values[12]=1024;shifted.values[13]=20;shifted.values[14]=-1024;
    joints=unchanged;
    const auto target=pe::world_point(shifted,{-.12f,.3f,.07f});
    auto result=pe::solve(joints,pe::Handle::left_hand,shifted,target);
    CHECK(result.accepted&&result.target_residual_m<.00025f);
}

static void workspace_cases()
{
    pe::Workspace w;const auto &base=*body_pose::library::entries[34].descriptor;const auto original=copy(base);
    CHECK(w.synchronize({2,34},&base,eye_gaze::identity(),"z_boudoir_bending_g9_18"));
    auto snapshot=w.snapshot();CHECK(snapshot.available&&!snapshot.modified&&snapshot.undo_depth==0);
    const auto initial=snapshot.token();
    auto drag=w.begin_drag(pe::Handle::left_hand,initial);CHECK(drag);
    CHECK(w.update_drag(drag,snapshot.handles[0].world).accepted);
    CHECK(w.commit_drag(drag)&&w.snapshot().undo_depth==0&&!w.snapshot().modified);
    drag=w.begin_drag(pe::Handle::left_hand,w.snapshot().token());CHECK(drag);
    CHECK(w.update_drag(drag,snapshot.handles[0].world+pe::Vec3{0,.02f,0}).accepted);
    CHECK(w.snapshot().modified&&w.snapshot().dragging);
    const auto preview=copy(*w.effective_descriptor({2,34}));const auto preview_state=w.snapshot();
    const auto refused=w.update_drag(drag,{10,10,10});
    CHECK(!refused.accepted&&refused.status==pe::EditStatus::rotation_limit);
    CHECK(w.snapshot().edit_status==pe::EditStatus::rotation_limit);
    CHECK(w.snapshot().revision==preview_state.revision&&w.snapshot().undo_depth==preview_state.undo_depth);
    CHECK(std::memcmp(preview.data(),w.effective_descriptor({2,34})->joints,sizeof(preview))==0);
    CHECK(!w.undo(w.snapshot().token()));
    CHECK(w.cancel_drag(drag));CHECK(!w.snapshot().modified&&w.snapshot().undo_depth==0);
    CHECK(!w.begin_drag(pe::Handle::left_hand,initial));
    for(unsigned i=0;i<40;++i)
    {
        snapshot=w.snapshot();drag=w.begin_drag(pe::Handle::left_hand,snapshot.token());CHECK(drag);
        CHECK(w.update_drag(drag,snapshot.handles[0].world+pe::Vec3{.0003f,.0002f,0}).accepted);
        CHECK(w.commit_drag(drag));
    }
    CHECK(w.snapshot().undo_depth==40);
    for(unsigned i=0;i<40;++i)CHECK(w.undo(w.snapshot().token()));
    CHECK(!w.undo(w.snapshot().token()));
    CHECK(w.reset(w.snapshot().token()));CHECK(!w.snapshot().modified);
    CHECK(std::memcmp(w.effective_descriptor({2,34})->joints,base.joints,sizeof(original))==0);
    snapshot=w.snapshot();drag=w.begin_drag(pe::Handle::right_foot,snapshot.token());CHECK(drag);
    CHECK(w.update_drag(drag,snapshot.handles[3].world+pe::Vec3{.01f,.01f,0}).accepted);
    CHECK(w.commit_drag(drag));
    pe::Record saved;CHECK(w.export_record(w.snapshot().token(),"My ankle correction",true,saved));
    CHECK(saved.custom&&saved.source==w.source_key());
    const auto edited=copy(*w.effective_descriptor({2,34}));
    CHECK(w.reset(w.snapshot().token()));
    CHECK(w.import_record(w.snapshot().token(),saved));
    CHECK(std::memcmp(edited.data(),w.effective_descriptor({2,34})->joints,sizeof(edited))==0);
    auto bad=saved;bad.source.joint_sha256[0]^=1;
    CHECK(!w.import_record(w.snapshot().token(),bad));
    bad=saved;bad.owned[0].values[8]+=.01f;
    CHECK(!w.import_record(w.snapshot().token(),bad));
    bad=saved;bad.owned[0].values[4]=NAN;
    CHECK(!w.import_record(w.snapshot().token(),bad));
    CHECK(!w.export_record(w.snapshot().token(),"Bad\nName",false,bad));
    snapshot=w.snapshot();drag=w.begin_drag(pe::Handle::left_hand,snapshot.token());CHECK(drag);
    w.release();CHECK(!w.snapshot().available&&!w.effective_descriptor({2,34}));
    CHECK(!w.update_drag(drag,{0,0,0}).accepted&&!w.import_record(snapshot.token(),saved));
    CHECK(w.synchronize({3,34},&base,eye_gaze::identity(),saved.source.id));
    CHECK(!w.snapshot().modified&&!w.begin_drag(pe::Handle::left_hand,snapshot.token()));
    CHECK(std::memcmp(base.joints,original.data(),sizeof(original))==0);
    pe::SourceKey recomputed;CHECK(pe::make_source_key(saved.source.id,base,recomputed));CHECK(recomputed==saved.source);
    constexpr std::array<std::uint8_t,32> python_digest{
        0x31,0x61,0x70,0xe9,0x1d,0xc8,0x07,0x6e,0x7d,0x73,0xa2,0x00,0x6a,0x30,0xad,0xd9,
        0xf0,0x3c,0x78,0x8d,0x10,0x84,0xd1,0x70,0xd5,0xac,0x82,0x84,0x48,0x4f,0xed,0x89};
    CHECK(recomputed.joint_sha256==python_digest);
    CHECK(pe::rig::source_ids.size()==std::size(body_pose::library::entries));
    CHECK(pe::rig::source_ids[34]=="z_boudoir_bending_g9_16cf9b42e473");
    // A moved object root cancels the in-progress drag and invalidates old UI
    // revision tokens, rather than applying a stale camera-plane target.
    snapshot=w.snapshot();drag=w.begin_drag(pe::Handle::left_hand,snapshot.token());CHECK(drag);
    CHECK(w.update_drag(drag,snapshot.handles[0].world+pe::Vec3{.01f,0,0}).accepted);
    auto moved=eye_gaze::identity();moved.values[12]=2;
    CHECK(w.synchronize({3,34},&base,moved,saved.source.id));
    CHECK(!w.snapshot().dragging&&!w.snapshot().modified);
    CHECK(!w.update_drag(drag,{0,0,0}).accepted);
    CHECK(!w.begin_drag(pe::Handle::left_hand,snapshot.token()));
}

static void fine_rotation_cases()
{
    pe::Workspace w;
    const auto &base=*body_pose::library::entries[0].descriptor;
    const auto original=copy(base);
    CHECK(w.synchronize({11,0},&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    const auto initial=w.snapshot().token();
    // Every exposed rotation has the same exact ownership contract. Finger
    // rotations are saved too; untouched face/scale/length bytes must survive.
    for(const auto input:pe::rig::owned_inputs)
    {
        const auto *control=pe::joint_rotation::control(input);CHECK(control);
        const auto view=w.rotation_view(input);CHECK(view.available&&view.supported==control->supported);
        if(!control->supported)
        {
            CHECK(!w.rotate_joint(w.snapshot().token(),input,1,1));
            CHECK(w.snapshot().edit_status==pe::EditStatus::unsupported_joint);
            CHECK(std::memcmp(w.effective_descriptor({11,0})->joints,original.data(),sizeof(original))==0);
            continue;
        }
        unsigned axis=0;while(axis<3&&(!control->axes[axis].visible||control->axes[axis].minimum==control->axes[axis].maximum))++axis;
        CHECK(axis<3);
        const float center=(control->axes[axis].minimum+control->axes[axis].maximum)*.5f;
        const float step=view.degrees[axis]>center?-1.0f:1.0f;
        CHECK(w.rotate_joint(w.snapshot().token(),input,axis,step));
        CHECK(std::abs(w.rotation_view(input).degrees[axis]-view.degrees[axis]-step)<.002f);
        const auto edited=copy(*w.effective_descriptor({11,0}));
        CHECK(std::memcmp(edited[input].values+4,original[input].values+4,sizeof(pe::Quat))!=0);
        for(std::size_t i=0;i<body_pose::joint_count;++i)
            for(std::size_t field=0;field<12;++field)
                if(i!=input || field<4 || field>7)
                    CHECK(std::memcmp(&edited[i].values[field],&original[i].values[field],sizeof(float))==0);
        pe::Record saved;CHECK(w.export_record(w.snapshot().token(),"Fine finger and body edit",true,saved));
        CHECK(w.undo(w.snapshot().token()));
        CHECK(std::memcmp(w.effective_descriptor({11,0})->joints,original.data(),sizeof(original))==0);
        CHECK(w.import_record(w.snapshot().token(),saved));
        CHECK(std::memcmp(w.effective_descriptor({11,0})->joints,edited.data(),sizeof(edited))==0);
        CHECK(w.reset(w.snapshot().token()));
    }
    CHECK(!w.rotate_joint(initial,36,0,1));
    for(std::uint16_t input:{std::uint16_t{0},std::uint16_t{45},std::uint16_t{46},std::uint16_t{128},std::uint16_t{429},std::uint16_t{65535}})
        CHECK(!w.rotate_joint(w.snapshot().token(),input,0,1));
    CHECK(!w.rotate_joint(w.snapshot().token(),36,3,1));
    CHECK(!w.rotate_joint(w.snapshot().token(),36,0,NAN));
    CHECK(!w.rotate_joint(w.snapshot().token(),36,0,16));
    const auto stable=w.snapshot();CHECK(w.rotate_joint(stable.token(),36,0,0));
    CHECK(w.snapshot().revision==stable.revision);
    auto drag=w.begin_drag(pe::Handle::left_hand,w.snapshot().token());CHECK(drag);
    CHECK(!w.rotate_joint(w.snapshot().token(),36,0,1));
    CHECK(w.cancel_drag(drag));
    CHECK(std::memcmp(base.joints,original.data(),sizeof(original))==0);
}

static void preserved_outside_range_cases()
{
    pe::Workspace workspace;const auto &base=*body_pose::library::entries[0].descriptor;
    CHECK(workspace.synchronize({17,0},&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    const auto input=pe::rig::finger_groups[1].inputs[1]; // left index base, Bend is source Z
    const auto *control=pe::joint_rotation::control(input);CHECK(control&&std::string_view(control->axes[2].label)=="Bend");
    pe::Record saved;CHECK(workspace.export_record(workspace.snapshot().token(),"Existing finger edit",true,saved));
    const auto owned=std::find(pe::rig::owned_inputs.begin(),pe::rig::owned_inputs.end(),input)-pe::rig::owned_inputs.begin();
    pe::joint_rotation::Angles angles{0,0,control->axes[2].maximum+20.};
    pe::rotation(saved.owned[owned],pe::joint_rotation::to_native(*control,angles));
    CHECK(workspace.import_record(workspace.snapshot().token(),saved));
    auto before=copy(*workspace.effective_descriptor({17,0}));const auto unchanged=workspace.snapshot();
    CHECK(!workspace.rotate_joint(unchanged.token(),input,2,1));
    CHECK(workspace.snapshot().edit_status==pe::EditStatus::rotation_limit);
    CHECK(workspace.snapshot().limited_input==input&&workspace.snapshot().limited_axis==2);
    CHECK(workspace.snapshot().revision==unchanged.revision&&workspace.snapshot().undo_depth==unchanged.undo_depth);
    CHECK(std::memcmp(before.data(),workspace.effective_descriptor({17,0})->joints,sizeof(before))==0);
    CHECK(workspace.rotate_joint(workspace.snapshot().token(),input,2,-1));
    CHECK(std::abs(workspace.rotation_view(input).degrees[2]-(angles[2]-1))<.002);
    CHECK(workspace.undo(workspace.snapshot().token()));
    CHECK(std::memcmp(before.data(),workspace.effective_descriptor({17,0})->joints,sizeof(before))==0);
    CHECK(workspace.reset(workspace.snapshot().token()));
    CHECK(std::memcmp(base.joints,workspace.effective_descriptor({17,0})->joints,sizeof(before))==0);
}

static void leg_control_cases()
{
    const auto &base=*body_pose::library::entries[0].descriptor;
    const auto original=copy(base);
    constexpr std::array<std::string_view,4> source_names{"thigh","shin","foot","toes"};
    std::array<bool,body_pose::joint_count> seen{};
    for(unsigned side=0;side<pe::rig::leg_groups.size();++side)
    {
        const auto &group=pe::rig::leg_groups[side];
        const auto &chain=pe::rig::chains[2+side];
        CHECK(std::string_view(group.label)==(side?"Right leg":"Left leg"));
        for(unsigned joint=0;joint<group.inputs.size();++joint)
        {
            const auto input=group.inputs[joint];
            CHECK(input<seen.size()&&!seen[input]);seen[input]=true;
            const auto *control=pe::joint_rotation::control(input);
            CHECK(control&&control->supported);
            CHECK(std::string_view(control->source_name)==std::string(side?"r_":"l_")+std::string(source_names[joint]));
            if(joint<3)CHECK(input==chain.inputs[chain.count-3+joint]);
            // The user-facing route must reach an actual limit-checked edit,
            // not the nearby heel/toe-tip helpers that follow their parents.
            pe::Workspace workspace;
            CHECK(workspace.synchronize({21,0},&base,eye_gaze::identity(),pe::rig::source_ids[0]));
            const auto before=workspace.snapshot();
            bool accepted=false;
            for(float amount:{.1f,-.1f})
                if(workspace.rotate_joint(before.token(),input,0,amount)){accepted=true;break;}
            CHECK(accepted);
            const auto edited=copy(*workspace.effective_descriptor({21,0}));
            CHECK(std::memcmp(edited[input].values+4,original[input].values+4,sizeof(float)*4)!=0);
            for(unsigned index=0;index<edited.size();++index)
                if(index!=input)CHECK(std::memcmp(&edited[index],&original[index],sizeof(edited[index]))==0);
            CHECK(std::memcmp(edited[input].values,original[input].values,sizeof(float)*4)==0);
            CHECK(std::memcmp(edited[input].values+8,original[input].values+8,sizeof(float)*4)==0);
            pe::Record saved;
            CHECK(workspace.export_record(workspace.snapshot().token(),"Leg edit",true,saved));
            CHECK(workspace.undo(workspace.snapshot().token()));
            CHECK(std::memcmp(base.joints,workspace.effective_descriptor({21,0})->joints,sizeof(original))==0);
            CHECK(workspace.import_record(workspace.snapshot().token(),saved));
            CHECK(std::memcmp(edited.data(),workspace.effective_descriptor({21,0})->joints,sizeof(edited))==0);
        }
    }
    CHECK(std::memcmp(base.joints,original.data(),sizeof(original))==0);
}

static void slider_transaction_cases()
{
    pe::Workspace w;const pe::Session session{33,0};
    const auto &base=*body_pose::library::entries[0].descriptor;
    CHECK(w.synchronize(session,&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    const auto original=copy(base);
    const auto input=pe::rig::finger_groups[1].inputs[1];
    const auto *control=pe::joint_rotation::control(input);CHECK(control);
    CHECK(w.snapshot().use_joint_limits);
    auto gesture=w.begin_rotation_edit(w.snapshot().token(),input,2);CHECK(gesture);
    CHECK(!w.set_joint_limits(w.snapshot().token(),false));
    CHECK(!w.update_rotation_edit(gesture,NAN));
    CHECK(!w.update_rotation_edit(gesture,control->axes[2].maximum+100));
    CHECK(w.cancel_drag(gesture));
    CHECK(!w.snapshot().undo_depth);
    CHECK(std::memcmp(original.data(),w.effective_descriptor(session)->joints,sizeof(original))==0);
    CHECK(w.set_joint_limits(w.snapshot().token(),false));
    const auto start=w.snapshot();
    gesture=w.begin_rotation_edit(start.token(),input,2);CHECK(gesture);
    for(float angle:{25.f,45.f,90.f,180.f,210.f})CHECK(w.update_rotation_edit(gesture,angle));
    CHECK(std::abs(w.rotation_view(input).degrees[2]-210)<.002f);
    CHECK(w.snapshot().undo_depth==0); // previews do not consume the undo history
    CHECK(w.commit_drag(gesture));CHECK(w.snapshot().undo_depth==1);
    const auto edited=copy(*w.effective_descriptor(session));
    CHECK(w.set_joint_limits(w.snapshot().token(),true));
    CHECK(std::memcmp(edited.data(),w.effective_descriptor(session)->joints,sizeof(edited))==0);
    pe::Record record;CHECK(w.export_record(w.snapshot().token(),"Slider finger",true,record));
    CHECK(w.undo(w.snapshot().token()));
    CHECK(std::memcmp(original.data(),w.effective_descriptor(session)->joints,sizeof(original))==0);
    CHECK(w.import_record(w.snapshot().token(),record));
    CHECK(std::memcmp(edited.data(),w.effective_descriptor(session)->joints,sizeof(edited))==0);
    CHECK(w.set_joint_limits(w.snapshot().token(),false));
    gesture=w.begin_rotation_edit(w.snapshot().token(),input,2);CHECK(gesture);
    CHECK(w.update_rotation_edit(gesture,-250));CHECK(w.cancel_drag(gesture));
    CHECK(std::memcmp(edited.data(),w.effective_descriptor(session)->joints,sizeof(edited))==0);
    for(std::uint16_t invalid:{std::uint16_t{0},std::uint16_t{128},std::uint16_t{65535}})
        CHECK(!w.begin_rotation_edit(w.snapshot().token(),invalid,0));
    CHECK(!w.begin_rotation_edit(start.token(),input,2)); // stale revision
    gesture=w.begin_rotation_edit(w.snapshot().token(),input,2);CHECK(gesture);
    w.release();CHECK(!w.update_rotation_edit(gesture,10));CHECK(!w.commit_drag(gesture));
    CHECK(w.synchronize({34,0},&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    CHECK(w.snapshot().use_joint_limits); // opt-out never leaks to another pose session
}

static void custom_joint_limit_cases()
{
    pe::Workspace w;const pe::Session session{36,0};
    const auto &base=*body_pose::library::entries[0].descriptor;
    CHECK(w.synchronize(session,&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    const auto original=copy(base);
    const auto input=pe::rig::finger_groups[1].inputs[1];
    const auto other=pe::rig::finger_groups[2].inputs[1];
    auto limits=*w.joint_limits(input);const auto defaults=limits;const auto other_defaults=w.joint_limits(other);
    const float angle=w.rotation_view(input).degrees[2];
    limits.axes[2]={angle-1,angle+1,true};
    const auto old=w.snapshot().token();
    CHECK(w.set_joint_limits(old,input,limits));
    CHECK(!w.set_joint_limits(old,input,defaults));
    CHECK(w.joint_limits(other)==other_defaults);
    CHECK(!w.snapshot().undo_depth);
    CHECK(std::memcmp(original.data(),w.effective_descriptor(session)->joints,sizeof(original))==0);
    auto invalid=limits;invalid.axes[2].minimum=NAN;
    CHECK(!w.set_joint_limits(w.snapshot().token(),input,invalid));
    invalid=limits;invalid.axes[2].minimum=invalid.axes[2].maximum+1;
    CHECK(!w.set_joint_limits(w.snapshot().token(),input,invalid));
    CHECK(w.joint_limits(input)==limits);
    auto gesture=w.begin_rotation_edit(w.snapshot().token(),input,2);CHECK(gesture);
    CHECK(!w.set_joint_limits(w.snapshot().token(),input,defaults));
    CHECK(!w.update_rotation_edit(gesture,angle+5));CHECK(w.cancel_drag(gesture));
    limits.enabled=false;CHECK(w.set_joint_limits(w.snapshot().token(),input,limits));
    gesture=w.begin_rotation_edit(w.snapshot().token(),input,2);CHECK(gesture);
    CHECK(w.update_rotation_edit(gesture,angle+5));CHECK(w.commit_drag(gesture));
    CHECK(w.snapshot().use_joint_limits&&w.joint_limits(other)==other_defaults);
    const auto edited=copy(*w.effective_descriptor(session));
    limits.enabled=true;CHECK(w.set_joint_limits(w.snapshot().token(),input,limits));
    CHECK(std::memcmp(edited.data(),w.effective_descriptor(session)->joints,sizeof(edited))==0);
    gesture=w.begin_rotation_edit(w.snapshot().token(),input,2);CHECK(gesture);
    CHECK(!w.update_rotation_edit(gesture,angle+6));
    CHECK(w.update_rotation_edit(gesture,angle+3));CHECK(w.commit_drag(gesture));
    CHECK(w.synchronize({37,0},&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    CHECK(w.joint_limits(input)==defaults);

    // A reachable finger target must remain constrained by the exact same
    // per-joint ranges as numeric edits, rather than just the global toggle.
    const auto &chain=pe::rig::finger_chains[1];
    auto joints=original;pe::LimitProfile profile;
    for(unsigned i=chain.count-3;i<chain.count;++i)
    {
        const auto joint=chain.inputs[i];const auto *c=pe::joint_rotation::control(joint);
        pe::joint_rotation::Angles a{};
        for(unsigned axis=0;axis<3;++axis)a[axis]=std::clamp(0.0,double(c->axes[axis].minimum),double(c->axes[axis].maximum));
        pe::rotation(joints[joint],pe::joint_rotation::to_native(*c,a));
        auto locked=*profile.get(joint);
        for(unsigned axis=0;axis<3;++axis)locked.axes[axis]={float(a[axis]),float(a[axis]),true};
        CHECK(profile.set(joint,locked));
    }
    const auto locked_original=joints;auto target_joints=joints;
    const auto tip=chain.inputs[chain.count-1];const auto *c=pe::joint_rotation::control(tip);
    pe::joint_rotation::Angles a{};CHECK(pe::joint_rotation::decode(*c,pe::rotation(joints[tip]),a));
    unsigned bend=0;while(bend<3&&std::string_view(c->axes[bend].label)!="Bend")++bend;CHECK(bend<3);
    a[bend]=20;pe::rotation(target_joints[tip],pe::joint_rotation::to_native(*c,a));
    std::array<pe::Frame,16> frames{};CHECK(pe::evaluate_chain(target_joints,chain,frames));
    const auto target=pe::fingertip(chain,frames);
    const auto locked_result=pe::solve_finger(joints,1,eye_gaze::identity(),target,true,&profile);
    CHECK(!locked_result.accepted||locked_result.target_residual_m>.001f);
    CHECK(pe::validate_rotation_change(locked_original,joints,&profile));
    for(unsigned i=chain.count-3;i<chain.count;++i)
    {auto unlocked=*profile.get(chain.inputs[i]);unlocked.enabled=false;CHECK(profile.set(chain.inputs[i],unlocked));}
    joints=locked_original;
    const auto free_result=pe::solve_finger(joints,1,eye_gaze::identity(),target,true,&profile);
    CHECK(free_result.accepted&&free_result.target_residual_m<.001f);
    CHECK(profile.get(other)==other_defaults);
}

static void finger_drag_cases()
{
    CHECK(pe::rig::finger_chains.size()==10);
    for(unsigned pose:{0u,12u,34u})for(std::size_t finger=0;finger<10;++finger)
    {
        const auto &chain=pe::rig::finger_chains[finger];
        auto joints=copy(*body_pose::library::entries[pose].descriptor);
        // Reachable targets constructed by a known anatomical bend. Both
        // native handed bases and the measured end-cap offsets participate.
        for(unsigned i=chain.count-3;i<chain.count;++i)
        {
            const auto *c=pe::joint_rotation::control(chain.inputs[i]);CHECK(c&&c->supported);
            pe::joint_rotation::Angles a{};
            for(unsigned axis=0;axis<3;++axis)
                a[axis]=std::clamp(0.0,double(c->axes[axis].minimum),double(c->axes[axis].maximum));
            pe::rotation(joints[chain.inputs[i]],pe::joint_rotation::to_native(*c,a));
        }
        const auto original=joints;
        std::array<pe::Frame,16> frames{};CHECK(pe::evaluate_chain(joints,chain,frames));
        const auto start=pe::fingertip(chain,frames);
        auto target_joints=joints;const auto tip=chain.inputs[chain.count-1];
        const auto *c=pe::joint_rotation::control(tip);pe::joint_rotation::Angles a{};
        CHECK(pe::joint_rotation::decode(*c,pe::rotation(joints[tip]),a));
        unsigned bend=0;while(bend<3&&std::string_view(c->axes[bend].label)!="Bend")++bend;CHECK(bend<3);
        a[bend]=std::clamp(a[bend]+20.0,double(c->axes[bend].minimum),double(c->axes[bend].maximum));
        pe::rotation(target_joints[tip],pe::joint_rotation::to_native(*c,a));
        CHECK(pe::evaluate_chain(target_joints,chain,frames));const auto target=pe::fingertip(chain,frames);
        CHECK(pe::length(pe::subtract(target,start))>.001f);
        const auto result=pe::solve_finger(joints,finger,eye_gaze::identity(),target,true);
        CHECK(result.accepted);CHECK(result.target_residual_m<.001f);
        CHECK(pe::validate_rotation_change(original,joints));
        for(unsigned input=0;input<joints.size();++input)
        {
            const bool owned=std::find(chain.inputs.begin()+chain.count-3,chain.inputs.begin()+chain.count,input)!=chain.inputs.begin()+chain.count;
            if(!owned)CHECK(std::memcmp(&joints[input],&original[input],sizeof(joints[input]))==0);
            CHECK(std::memcmp(joints[input].values,original[input].values,4*sizeof(float))==0);
            CHECK(std::memcmp(joints[input].values+8,original[input].values+8,4*sizeof(float))==0);
        }
        joints=original;
        CHECK(pe::solve_finger(joints,finger,eye_gaze::identity(),start,true).accepted);
        CHECK(std::memcmp(joints.data(),original.data(),sizeof(joints))==0);
        CHECK(!pe::solve_finger(joints,finger,eye_gaze::identity(),{NAN,0,0},false).accepted);
        CHECK(std::memcmp(joints.data(),original.data(),sizeof(joints))==0);
    }
    pe::Workspace w;const pe::Session session{35,0};const auto &base=*body_pose::library::entries[0].descriptor;
    CHECK(w.synchronize(session,&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    const auto before=w.snapshot();CHECK(before.handles.size()==pe::handle_count);
    for(unsigned index=8;index<18;++index)
    {
        auto gesture=w.begin_drag(static_cast<pe::Handle>(index),w.snapshot().token());CHECK(gesture);
        CHECK(w.update_drag(gesture,before.handles[index].world).accepted);CHECK(w.commit_drag(gesture));
        CHECK(w.snapshot().undo_depth==0);
    }
}

static void native_root_alignment_cases()
{
    namespace fixture=character_transform_fixture;
    const auto &source=*body_pose::library::entries[41].descriptor;
    pe::Matrix object{},adjusted{};body_pose::JointParams native{};
    std::copy(fixture::object_root.begin(),fixture::object_root.end(),object.values);
    std::copy(fixture::native_root.begin(),fixture::native_root.end(),native.values);
    CHECK(pe::editor_root(object,source.joints[0],native,adjusted));
    pe::Workspace workspace;CHECK(workspace.synchronize({91,41},&source,adjusted,pe::rig::source_ids[41]));
    pe::Record captured{};captured.source=workspace.source_key();captured.name="Retained user finger observation";captured.custom=true;
    for(unsigned i=0;i<70;++i)std::copy(fixture::owned[i].begin(),fixture::owned[i].end(),captured.owned[i].values);
    CHECK(workspace.import_record(workspace.snapshot().token(),captured));
    const auto captured_joints=copy(*workspace.effective_descriptor({91,41}));
    const auto view=workspace.snapshot();
    for(unsigned finger=0;finger<10;++finger)
    {
        const auto &record=fixture::native_fingers[finger];const auto &tip=pe::rig::finger_chains[finger].tip;
        // Independent native OutputWorld layout, including separate scales.
        std::array<float,3> xyz{};
        for(unsigned row=0;row<3;++row)
        {
            xyz[row]=record[row*4+3];
            for(unsigned col=0;col<3;++col)xyz[row]+=record[row*4+col]*record[12+col]*tip[col];
        }
        const auto expected=pe::world_point(object,{xyz[0],xyz[1],xyz[2]});
        const auto residual=pe::length(pe::subtract(expected,view.handles[8+finger].world));
        // Scene X is -1151 metres: one float ULP is 0.122 mm. Independent
        // multiplication orders can differ by two ULPs without a rig error.
        if(residual>=.0003f)std::fprintf(stderr,"Captured finger %u alignment residual: %.9f metres\n",finger,residual);
        CHECK(residual<.0003f);
        auto drag=workspace.begin_drag(static_cast<pe::Handle>(8+finger),workspace.snapshot().token());CHECK(drag);
        CHECK(workspace.update_drag(drag,view.handles[8+finger].world).accepted);
        CHECK(workspace.commit_drag(drag));CHECK(workspace.snapshot().undo_depth==view.undo_depth);
    }
    CHECK(std::memcmp(workspace.effective_descriptor({91,41})->joints,captured_joints.data(),sizeof(pe::Joints))==0);
    CHECK(pe::editor_root(object,source.joints[0],source.joints[0],adjusted));
    CHECK(std::memcmp(&adjusted,&object,sizeof(object))==0);
    native.values[7]=NAN;const auto saved=adjusted;
    CHECK(!pe::editor_root(object,source.joints[0],native,adjusted));
    CHECK(std::memcmp(&adjusted,&saved,sizeof(saved))==0);
}

static void point_lock_cases()
{
    pe::Workspace w;const pe::Session session{101,0};const auto &base=*body_pose::library::entries[0].descriptor;
    CHECK(w.synchronize(session,&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    CHECK(w.set_joint_limits(w.snapshot().token(),false));
    const auto start=w.snapshot();
    CHECK(w.set_pin(start.token(),pe::Handle::left_foot,true));
    CHECK(!w.set_pin(start.token(),pe::Handle::right_foot,true)); // stale revision
    CHECK(w.set_pin(w.snapshot().token(),pe::Handle::right_foot,true));
    CHECK(!w.begin_drag(pe::Handle::left_foot,w.snapshot().token()));
    CHECK(w.snapshot().edit_status==pe::EditStatus::pin_conflict);
    // Pelvis movement actually needs compensation in both legs.
    CHECK(w.rotate_joint(w.snapshot().token(),3,0,.5f));
    for(unsigned i:{2u,3u})CHECK(pe::length(pe::subtract(start.handles[i].world,w.snapshot().handles[i].world))<.0003f);
    CHECK(std::memcmp(base.joints[3].values+4,w.effective_descriptor(session)->joints[3].values+4,sizeof(pe::Quat))!=0);
    CHECK(w.undo(w.snapshot().token()));
    CHECK(std::memcmp(base.joints,w.effective_descriptor(session)->joints,sizeof(pe::Joints))==0);
    CHECK(w.snapshot().handles[2].locked&&w.snapshot().handles[3].locked);
    // Fine ankle rotation changes the foot's angle without moving its locked pivot.
    CHECK(w.rotate_joint(w.snapshot().token(),8,0,.01f));
    CHECK(pe::length(pe::subtract(start.handles[2].world,w.snapshot().handles[2].world))<.000001f);
    CHECK(w.set_pin(w.snapshot().token(),pe::Handle::left_knee,true));
    const auto pinned=w.snapshot();const auto before=copy(*w.effective_descriptor(session));
    // A rigidly pinned thigh of fixed length cannot follow this displacement.
    CHECK(!w.rotate_joint(w.snapshot().token(),2,1,15));
    CHECK(w.snapshot().edit_status==pe::EditStatus::pin_conflict);
    CHECK(std::memcmp(before.data(),w.effective_descriptor(session)->joints,sizeof(before))==0);
    for(unsigned i:{2u,3u,6u})CHECK(pe::length(pe::subtract(pinned.handles[i].world,w.snapshot().handles[i].world))<.000001f);
    auto moved=eye_gaze::identity();moved.values[12]=4;moved.values[13]=2;
    CHECK(w.synchronize(session,&base,moved,pe::rig::source_ids[0]));
    CHECK(w.snapshot().handles[2].locked);
    CHECK(pe::length(pe::subtract(w.snapshot().handles[2].world,pinned.handles[2].world+pe::Vec3{4,2,0}))<.000001f);
    CHECK(w.reset(w.snapshot().token()));
    for(const auto &handle:w.snapshot().handles)CHECK(!handle.locked);
    CHECK(w.set_pin(w.snapshot().token(),pe::Handle::left_index,true));
    const auto tip=w.snapshot().handles[9].world;
    // Other hand moves while this finger point stays fixed.
    CHECK(w.rotate_joint(w.snapshot().token(),37,0,1));
    CHECK(pe::length(pe::subtract(w.snapshot().handles[9].world,tip))<.000001f);
    w.release();CHECK(!w.snapshot().available);
}

static void popup_layout_cases()
{
    namespace pl=pe::popup_layout;
    for(const auto viewport:{pl::Rect{8,8,800,600},pl::Rect{8,8,1904,1064},pl::Rect{8,8,3424,1424}})
        for(float x:{0.0f,.2f,.5f,.8f,1.0f})for(float y:{0.0f,.5f,1.0f})
        {
            const float ax=viewport.x+x*viewport.width,ay=viewport.y+y*viewport.height;
            const std::array<pl::Rect,2> obstacles{{{ax-42,ay-160,84,320},{8,8,180,280}}};
            const auto result=pl::place(viewport,obstacles,ax,ay,1);
            CHECK(result);CHECK(pl::contains(viewport,*result));
            for(auto obstacle:obstacles)CHECK(!pl::overlaps(*result,obstacle));
            const auto stable=pl::place(viewport,obstacles,ax,ay,1,result);
            CHECK(stable&&stable->x==result->x&&stable->y==result->y);
        }
    const std::array<pl::Rect,1> full{{{0,0,800,600}}};
    CHECK(!pl::place({0,0,800,600},full,400,300,1));
    CHECK(!pl::place({0,0,800,600},{},NAN,300,1));
    CHECK(!pl::place({0,0,800,600},{},400,300,0));
}

static void additional_joint_marker_cases()
{
    CHECK(pe::handle_count==70);
    pe::Workspace w;const pe::Session session{104,0};const auto &base=*body_pose::library::entries[0].descriptor;
    CHECK(w.synchronize(session,&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    const auto initial=w.snapshot();const auto original=copy(base);
    std::array<bool,body_pose::joint_count> seen{};
    for(const auto &handle:initial.handles)
    {
        const auto input=pe::handle_input(handle.id);CHECK(input<body_pose::joint_count);
        if(static_cast<unsigned>(handle.id)<66)CHECK(!seen[input]);
        else CHECK(seen[input]);
        seen[input]=true;
        CHECK(pe::joint_rotation::control(input)->supported);
        auto drag=w.begin_drag(handle.id,w.snapshot().token());CHECK(drag);
        CHECK(w.update_drag(drag,handle.world).accepted);CHECK(w.commit_drag(drag));
        CHECK(std::memcmp(original.data(),w.effective_descriptor(session)->joints,sizeof(original))==0);
        CHECK(w.set_pin(w.snapshot().token(),handle.id,true));
        CHECK(w.set_pin(w.snapshot().token(),handle.id,false));
    }
    for(const auto &control:pe::rig::rotation_controls)CHECK(seen[control.input]==control.supported);
    for(unsigned index=pe::tip_handle_end;index<pe::handle_count;++index)
    {
        const auto &handle=initial.handles[index];const auto input=pe::handle_input(handle.id);
        if(input==30||input==31||input==32||input==33)
        {
            const auto hand=initial.handles[(input==31||input==33)?1:0].world;
            CHECK(std::any_of(handle.limb.begin(),handle.limb.end(),[&](pe::Vec3 point){return pe::length(pe::subtract(point,hand))<.000001f;}));
        }
        if(pe::finger_handle(index))
        {
            bool contains_tip=false;
            for(unsigned tip=pe::limb_handle_count;tip<pe::tip_handle_end;++tip)
                for(const auto point:handle.limb)
                    contains_tip=contains_tip||pe::length(pe::subtract(point,initial.handles[tip].world))<.000001f;
            CHECK(contains_tip);
        }
    }
    // Reach an independently generated intermediate-finger joint location.
    CHECK(w.set_joint_limits(w.snapshot().token(),false));
    for(unsigned index=pe::tip_handle_end;index<pe::handle_count;++index)
    {
        const auto &chain=pe::rig::joint_handles[index-pe::tip_handle_end];
        if(!chain.finger||chain.count<14)continue;
        auto reference=original;const auto input=chain.inputs[chain.count-2];
        const auto *control=pe::joint_rotation::control(input);pe::joint_rotation::Angles angles{};
        CHECK(pe::joint_rotation::decode(*control,pe::rotation(reference[input]),angles));
        angles[0]+=1;pe::rotation(reference[input],pe::joint_rotation::to_native(*control,angles));
        pe::Vec3 target{};CHECK(pe::handle_point(reference,static_cast<pe::Handle>(index),target));
        const auto drag=w.begin_drag(static_cast<pe::Handle>(index),w.snapshot().token());CHECK(drag);
        const auto result=w.update_drag(drag,target);CHECK(result.accepted);CHECK(result.target_residual_m<.0005f);
        CHECK(w.cancel_drag(drag));
        CHECK(std::memcmp(original.data(),w.effective_descriptor(session)->joints,sizeof(original))==0);
    }
}

static void supplemental_chest_cases()
{
    const auto &source=*body_pose::library::entries[0].descriptor;
    pe::Workspace workspace;const pe::Session session{205,0};
    std::array<pe::Quat,2> native{pe::rotation(source.joints[49]),pe::rotation(source.joints[50])};
    CHECK(workspace.synchronize(session,&source,eye_gaze::identity(),pe::rig::source_ids[0],&native));
    CHECK(!workspace.snapshot().modified);
    CHECK(workspace.effective_descriptor(session)->valid_bits==source.valid_bits);
    for(unsigned side=0;side<2;++side)
    {
        const auto input=pe::rig::supplemental_inputs[side];
        const auto before=copy(*workspace.effective_descriptor(session));
        const auto view=workspace.rotation_view(input);CHECK(view.available&&view.supported);
        CHECK(workspace.rotate_joint(workspace.snapshot().token(),input,0,2));
        const auto *effective=workspace.effective_descriptor(session);
        CHECK(body_pose::owns_base_joint(*effective,input));
        CHECK(!body_pose::owns_base_joint(*effective,pe::rig::supplemental_inputs[1-side]));
        for(unsigned i=0;i<body_pose::joint_count;++i)
            if(i!=input)CHECK(std::memcmp(&before[i],&effective->joints[i],sizeof(before[i]))==0);
        pe::Record saved;CHECK(workspace.export_record(workspace.snapshot().token(),"Chest edit",true,saved));
        CHECK(saved.supplemental[side]&&!saved.supplemental[1-side]);
        CHECK(workspace.reset(workspace.snapshot().token()));
        CHECK(workspace.effective_descriptor(session)->valid_bits==source.valid_bits);
        CHECK(workspace.import_record(workspace.snapshot().token(),saved));
        CHECK(body_pose::owns_base_joint(*workspace.effective_descriptor(session),input));
        CHECK(workspace.undo(workspace.snapshot().token()));
        CHECK(workspace.effective_descriptor(session)->valid_bits==source.valid_bits);
        CHECK(!workspace.rotate_joint(workspace.snapshot().token(),input,0,15));
        const auto snapshot=workspace.snapshot();const auto &handle=snapshot.handles[64+side];
        auto moved=before;pe::joint_rotation::Angles angles{};
        const auto *control=pe::joint_rotation::control(input);
        CHECK(pe::joint_rotation::decode(*control,pe::rotation(moved[input]),angles));angles[1]+=2;
        pe::rotation(moved[input],pe::joint_rotation::to_native(*control,angles));
        pe::Vec3 target{};CHECK(pe::handle_point(moved,handle.id,target));
        const auto drag=workspace.begin_drag(handle.id,snapshot.token());CHECK(drag);
        CHECK(workspace.update_drag(drag,target).accepted);
        for(unsigned i=0;i<body_pose::joint_count;++i)
            if(i!=input)CHECK(std::memcmp(&before[i],&workspace.effective_descriptor(session)->joints[i],sizeof(before[i]))==0);
        CHECK(workspace.cancel_drag(drag));
        CHECK(workspace.effective_descriptor(session)->valid_bits==source.valid_bits);
    }
    // Native animated starting rotations do not become an implicit override.
    native[0]=pe::joint_rotation::to_native(*pe::joint_rotation::control(49),{3,2,1});
    workspace.release();CHECK(workspace.synchronize(session,&source,eye_gaze::identity(),pe::rig::source_ids[0],&native));
    CHECK(!workspace.snapshot().modified);
    CHECK(workspace.effective_descriptor(session)->valid_bits==source.valid_bits);
    CHECK(workspace.rotate_joint(workspace.snapshot().token(),49,0,1));
    const auto *effective=workspace.effective_descriptor(session);
    std::array<body_pose::JointParams,body_pose::base_joint_count> cache{};
    std::memcpy(cache.data(),source.joints,sizeof(cache));
    auto read=[](std::uintptr_t address,auto &out){std::memcpy(&out,reinterpret_cast<void *>(address),sizeof(out));return true;};
    body_pose::BaseCachePlan plan;CHECK(plan.prepare(reinterpret_cast<std::uintptr_t>(cache.data()),0,*effective,true,read));
    CHECK(std::memcmp(&plan.merged[49],&effective->joints[49],sizeof(cache[49]))==0);
    cache[49]=effective->joints[49];plan.restore_owned_inputs();
    CHECK(std::memcmp(&cache[49],&source.joints[49],sizeof(cache[49]))==0);
    CHECK(workspace.reset(workspace.snapshot().token()));
    CHECK(std::memcmp(workspace.effective_descriptor(session)->joints[49].values+4,&native[0],sizeof(native[0]))==0);
}

static void leg_segment_cases()
{
    const auto &base=*body_pose::library::entries[0].descriptor;const auto original=copy(base);
    for(unsigned index=66;index<70;++index)
    {
        const auto &chain=pe::rig::joint_handles[index-pe::tip_handle_end];
        CHECK(chain.label&&std::string_view(chain.label).ends_with(" segment"));
        pe::Workspace workspace;const pe::Session session{208,0};
        CHECK(workspace.synchronize(session,&base,eye_gaze::identity(),pe::rig::source_ids[0]));
        CHECK(workspace.set_joint_limits(workspace.snapshot().token(),false));
        const auto input=chain.input;const auto *control=pe::joint_rotation::control(input);
        auto target_pose=original;pe::joint_rotation::Angles angles{};
        CHECK(pe::joint_rotation::decode(*control,pe::rotation(target_pose[input]),angles));angles[0]+=2;
        pe::rotation(target_pose[input],pe::joint_rotation::to_native(*control,angles));
        pe::Vec3 target{};CHECK(pe::handle_point(target_pose,static_cast<pe::Handle>(index),target));
        const auto drag=workspace.begin_drag(static_cast<pe::Handle>(index),workspace.snapshot().token());CHECK(drag);
        const auto result=workspace.update_drag(drag,target);CHECK(result.accepted&&result.target_residual_m<.0005f);
        for(unsigned i=0;i<body_pose::joint_count;++i)if(i!=input)
            CHECK(std::memcmp(&workspace.effective_descriptor(session)->joints[i],&original[i],sizeof(original[i]))==0);
        CHECK(workspace.cancel_drag(drag));
    }
}

static void chest_scale_cases()
{
    const auto &source=*body_pose::library::entries[0].descriptor;
    pe::Workspace workspace;const pe::Session session{308,0};
    CHECK(workspace.synchronize(session,&source,eye_gaze::identity(),pe::rig::source_ids[0],nullptr,false));
    CHECK(!workspace.scale_view(4).available);
    CHECK(!workspace.begin_scale_edit(workspace.snapshot().token(),4));
    for(unsigned side=0;side<2;++side)
    {
        const auto input=pe::rig::supplemental_inputs[side];
        const auto before=copy(*workspace.effective_descriptor(session));
        const auto initial=workspace.snapshot();
        CHECK(workspace.scale_view(input).percent==0);
        const auto edit=workspace.begin_scale_edit(initial.token(),input);CHECK(edit);
        CHECK(!workspace.update_rotation_edit(edit,10));
        CHECK(!workspace.update_drag(edit,{}).accepted);
        CHECK(!workspace.begin_scale_edit(initial.token(),input));
        for(float bad:{-101.0f,-100.0f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN(),1e10f})
            CHECK(!workspace.update_scale_edit(edit,bad));
        CHECK(!std::memcmp(before.data(),workspace.effective_descriptor(session)->joints,sizeof(before)));
        CHECK(workspace.update_scale_edit(edit,12.5f));
        CHECK(workspace.update_scale_edit(edit,25.0f));
        CHECK(workspace.snapshot().available&&workspace.snapshot().undo_depth==initial.undo_depth);
        const auto *effective=workspace.effective_descriptor(session);
        CHECK(body_pose::owns_base_joint(*effective,input));
        CHECK(!body_pose::owns_base_joint(*effective,pe::rig::supplemental_inputs[1-side]));
        for(unsigned joint=0;joint<body_pose::joint_count;++joint)for(unsigned field=0;field<12;++field)
            if(joint!=input||field>2)CHECK(!std::memcmp(&before[joint].values[field],&effective->joints[joint].values[field],sizeof(float)));
        const auto &chain=pe::rig::joint_handles[64+side-pe::tip_handle_end];
        std::array<pe::Frame,16> frames{};CHECK(pe::evaluate_chain(before,chain,frames));
        const auto centre=frames[chain.count-1].position;
        const auto initial_point=initial.handles[64+side].world;
        CHECK(pe::length(pe::subtract(workspace.snapshot().handles[64+side].world,
            centre+pe::subtract(initial_point,centre)*1.25f))<1e-6f);
        CHECK(workspace.commit_drag(edit));
        CHECK(!workspace.update_scale_edit(edit,120));
        pe::Record saved;CHECK(workspace.export_record(workspace.snapshot().token(),"Scaled chest",true,saved));
        CHECK(!saved.supplemental[side]&&saved.supplemental_scale[side]==1.25f&&!saved.supplemental_scale[1-side]);
        CHECK(workspace.reset(workspace.snapshot().token()));
        CHECK(workspace.import_record(workspace.snapshot().token(),saved));
        CHECK(workspace.scale_view(input).percent==25);
        CHECK(workspace.undo(workspace.snapshot().token()));
        CHECK(!std::memcmp(before.data(),workspace.effective_descriptor(session)->joints,sizeof(before)));
        CHECK(workspace.effective_descriptor(session)->valid_bits==source.valid_bits);
        const auto cancel=workspace.begin_scale_edit(workspace.snapshot().token(),input);CHECK(cancel);
        CHECK(workspace.update_scale_edit(cancel,-25));CHECK(workspace.cancel_drag(cancel));
        CHECK(workspace.scale_view(input).percent==0);
        CHECK(!workspace.begin_scale_edit(initial.token(),input));
        CHECK(workspace.set_pin(workspace.snapshot().token(),static_cast<pe::Handle>(64+side),true));
        const auto pinned=workspace.begin_scale_edit(workspace.snapshot().token(),input);CHECK(pinned);
        CHECK(!workspace.update_scale_edit(pinned,50));CHECK(workspace.cancel_drag(pinned));
        CHECK(workspace.scale_view(input).percent==0);
        CHECK(workspace.set_pin(workspace.snapshot().token(),static_cast<pe::Handle>(64+side),false));
    }
    // Preserve observed native scale as the unowned baseline; no hidden reset.
    const std::array<float,2> native_scales{1.1f,.9f};workspace.release();
    CHECK(workspace.synchronize(session,&source,eye_gaze::identity(),pe::rig::source_ids[0],nullptr,false,&native_scales));
    CHECK(!workspace.snapshot().modified&&workspace.effective_descriptor(session)->valid_bits==source.valid_bits);
    CHECK(workspace.scale_view(49).percent==0);
    const auto native_edit=workspace.begin_scale_edit(workspace.snapshot().token(),49);CHECK(native_edit);
    CHECK(workspace.update_scale_edit(native_edit,25));
    CHECK(workspace.effective_descriptor(session)->joints[49].values[0]==native_scales[0]*1.25f);
    CHECK(workspace.update_scale_edit(native_edit,0));CHECK(workspace.commit_drag(native_edit));
    CHECK(!workspace.snapshot().modified&&workspace.effective_descriptor(session)->valid_bits==source.valid_bits);
    for(unsigned side=0;side<2;++side)
    {
        const auto input=pe::rig::supplemental_inputs[side],other=pe::rig::supplemental_inputs[1-side];
        const auto edit=workspace.begin_scale_edit(workspace.snapshot().token(),input);CHECK(edit);
        CHECK(workspace.update_scale_edit(edit,25));
        CHECK(!workspace.match_other_scale(workspace.snapshot().token(),input));
        CHECK(workspace.commit_drag(edit));
        const auto before=copy(*workspace.effective_descriptor(session));const auto snapshot=workspace.snapshot();
        CHECK(!workspace.match_other_scale(snapshot.token(),4));
        CHECK(workspace.match_other_scale(snapshot.token(),input));
        CHECK(!workspace.match_other_scale(snapshot.token(),input)); // stale revision
        CHECK(workspace.snapshot().undo_depth==snapshot.undo_depth+1);
        CHECK(std::abs(workspace.effective_descriptor(session)->joints[other].values[0]-native_scales[1-side]*1.25f)<1e-6f);
        CHECK(std::abs(workspace.scale_view(input).percent-workspace.scale_view(other).percent)<.00002f);
        for(unsigned joint=0;joint<body_pose::joint_count;++joint)for(unsigned field=0;field<12;++field)
            if(joint!=other||field>2)CHECK(!std::memcmp(&before[joint].values[field],&workspace.effective_descriptor(session)->joints[joint].values[field],sizeof(float)));
        CHECK(workspace.match_other_scale(workspace.snapshot().token(),input));
        CHECK(workspace.snapshot().undo_depth==snapshot.undo_depth+1); // already matched: no empty undo
        CHECK(workspace.undo(workspace.snapshot().token()));
        CHECK(!std::memcmp(before.data(),workspace.effective_descriptor(session)->joints,sizeof(before)));
        CHECK(workspace.reset(workspace.snapshot().token()));
    }
}

static void undo_history_cases()
{
    CHECK(sizeof(pe::Workspace)<128*1024); // History must not consume the native caller's stack.
    pe::Workspace workspace;const pe::Session session{209,0};
    const auto &base=*body_pose::library::entries[0].descriptor;
    CHECK(workspace.synchronize(session,&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    CHECK(workspace.set_joint_limits(workspace.snapshot().token(),false));
    std::vector<pe::Joints> history{copy(*workspace.effective_descriptor(session))};
    std::vector<std::array<std::uint8_t,body_pose::validity_bytes>> masks;
    auto remember=[&] {
        masks.emplace_back();std::memcpy(masks.back().data(),workspace.effective_descriptor(session)->valid_bits,masks.back().size());
    };
    remember();
    // Mix complete slider gestures across both optional breast channels and a
    // leg. Overflow must retain the last 120 exact poses, including ownership.
    constexpr unsigned changes=130;
    constexpr std::array<std::uint16_t,3> inputs{49,50,4};
    for(unsigned i=0;i<changes;++i)
    {
        const auto before=workspace.snapshot();
        const bool scaling=i%4==3;
        const auto drag=scaling?workspace.begin_scale_edit(before.token(),pe::rig::supplemental_inputs[(i/4)%2]):
            workspace.begin_rotation_edit(before.token(),inputs[i%inputs.size()],0);CHECK(drag);
        const float angle=float(i+1)*.02f;
        CHECK(scaling?workspace.update_scale_edit(drag,angle*.5f):workspace.update_rotation_edit(drag,angle*.5f));
        CHECK(scaling?workspace.update_scale_edit(drag,angle):workspace.update_rotation_edit(drag,angle));
        CHECK(workspace.snapshot().undo_depth==before.undo_depth);
        CHECK(workspace.commit_drag(drag));
        CHECK(workspace.snapshot().undo_depth==std::min<std::size_t>(i+1,120));
        history.push_back(copy(*workspace.effective_descriptor(session)));remember();
    }
    pe::UndoShortcut shortcut;
    CHECK(!shortcut.update(true,false,false,true,1));
    for(unsigned remaining=changes;remaining>changes-120;--remaining)
    {
        CHECK(shortcut.update(true,true,false,true,1));
        CHECK(workspace.undo(workspace.snapshot().token()));
        CHECK(!shortcut.update(true,true,false,true,1)); // A held key cannot drain the history.
        CHECK(!shortcut.update(true,false,false,true,1));
        const auto *restored=workspace.effective_descriptor(session);
        CHECK(std::memcmp(restored->joints,history[remaining-1].data(),sizeof(pe::Joints))==0);
        CHECK(std::memcmp(restored->valid_bits,masks[remaining-1].data(),body_pose::validity_bytes)==0);
        CHECK(workspace.snapshot().undo_depth==remaining-(changes-120)-1);
    }
    const auto exhausted=workspace.snapshot();CHECK(!workspace.undo(exhausted.token()));
    CHECK(workspace.snapshot().revision==exhausted.revision);
    CHECK(workspace.reset(workspace.snapshot().token()));
    CHECK(workspace.undo(workspace.snapshot().token())); // Reset is itself one reversible correction.
    CHECK(std::memcmp(workspace.effective_descriptor(session)->joints,history[10].data(),sizeof(pe::Joints))==0);
    CHECK(workspace.synchronize({210,0},&base,eye_gaze::identity(),pe::rig::source_ids[0]));
    CHECK(workspace.snapshot().undo_depth==0&&!workspace.undo(workspace.snapshot().token()));
}

static void undo_shortcut_cases()
{
    pe::UndoShortcut shortcut;
    CHECK(!shortcut.update(true,true,false,true,1)); // Never inherit a held shortcut on initialization.
    CHECK(!shortcut.update(true,false,false,true,1));
    CHECK(shortcut.update(true,true,false,true,1));
    CHECK(!shortcut.update(true,true,false,true,1));
    CHECK(!shortcut.update(true,false,false,true,1));
    CHECK(!shortcut.update(true,true,false,false,1)); // Text entry, gesture, unfocused or no pose/history.
    CHECK(!shortcut.update(true,true,false,true,1));  // No deferred undo when that block clears.
    CHECK(!shortcut.update(false,false,false,true,1));
    CHECK(!shortcut.update(false,true,false,true,1));
    CHECK(!shortcut.update(true,true,false,true,1)); // Ctrl after Z is not a new Z press.
    CHECK(!shortcut.update(true,false,false,true,1));
    CHECK(!shortcut.update(true,true,true,true,1)); // Ctrl+Shift+Z / Alt chords are not undo.
    CHECK(!shortcut.update(true,false,false,true,1));
    CHECK(!shortcut.update(true,true,false,true,2)); // Focus changed between sampled frames.
    CHECK(!shortcut.update(true,true,false,true,2));
    CHECK(!shortcut.update(true,false,false,true,2));
    CHECK(shortcut.update(true,true,false,true,2));
}

static void movable_popup_cases()
{
    namespace layout=pe::popup_layout;
    const layout::Rect viewport{8,8,1904,1064};
    const layout::Rect manual{440,250,600,700};
    auto kept=layout::keep_visible(viewport,manual);CHECK(kept&&layout::same(*kept,manual));
    // Position and size chosen by a user are not re-fitted to the automatic
    // 360x520 default or the moving limb. Only viewport recovery constrains them.
    kept=layout::keep_visible({8,8,784,584},manual);
    CHECK(kept&&layout::contains({8,8,784,584},*kept));
    CHECK(kept->width==600&&kept->height==584&&kept->x==192&&kept->y==8);
    kept=layout::keep_visible(viewport,{-900,-120,320,400});
    CHECK(kept&&kept->x==8&&kept->y==8&&kept->width==320&&kept->height==400);
    CHECK(!layout::keep_visible({0,0,0,900},manual));
    CHECK(!layout::keep_visible(viewport,{NAN,0,300,400}));
}

static void direct_limit_lock_cases()
{
    pe::Workspace workspace;const auto &base=*body_pose::library::entries[0].descriptor;
    CHECK(workspace.synchronize({301,0},&base,eye_gaze::identity(),pe::rig::source_ids[0],nullptr,false));
    for(const auto &h:workspace.snapshot().handles)CHECK(!h.limited);
    auto before=copy(*workspace.effective_descriptor({301,0}));
    auto custom=*workspace.joint_limits(34);custom.axes[0].minimum=-42;
    CHECK(workspace.set_joint_limits(workspace.snapshot().token(),34,custom));
    CHECK(workspace.set_joint_limit_enabled(workspace.snapshot().token(),34,true));
    CHECK(workspace.snapshot().use_joint_limits);
    for(auto input:pe::rig::control_inputs)if(auto limit=workspace.joint_limits(input))CHECK(limit->enabled==(input==34));
    for(const auto &h:workspace.snapshot().handles)CHECK(h.limited==(pe::handle_input(h.id)==34));
    CHECK(workspace.joint_limits(34)->axes[0].minimum==-42);
    CHECK(workspace.set_joint_limit_enabled(workspace.snapshot().token(),36,true));
    CHECK(workspace.joint_limits(34)->enabled&&workspace.joint_limits(36)->enabled);
    CHECK(workspace.set_joint_limit_enabled(workspace.snapshot().token(),34,false));
    CHECK(!workspace.joint_limits(34)->enabled&&workspace.joint_limits(36)->enabled);
    CHECK(!workspace.set_joint_limit_enabled({{300,0},workspace.snapshot().revision},36,false));
    CHECK(std::memcmp(before.data(),workspace.effective_descriptor({301,0})->joints,sizeof(before))==0);
    CHECK(workspace.snapshot().undo_depth==0);
    const auto drag=workspace.begin_rotation_edit(workspace.snapshot().token(),36,0);CHECK(bool(drag));
    CHECK(!workspace.set_joint_limit_enabled(workspace.snapshot().token(),36,false));
    CHECK(workspace.cancel_drag(drag));
    CHECK(workspace.synchronize({302,0},&base,eye_gaze::identity(),pe::rig::source_ids[0],nullptr,false));
    CHECK(!workspace.snapshot().use_joint_limits);
}

static void status_snapshot_cases()
{
    pe::Workspace workspace;
    const auto compare=[&]
    {
        const auto full=workspace.snapshot();const auto status=workspace.status_snapshot();
        CHECK(full.available==status.available&&full.dragging==status.dragging);
        CHECK(full.session==status.session&&full.revision==status.revision&&full.undo_depth==status.undo_depth);
    };
    compare();
    CHECK(workspace.synchronize({600,0},body_pose::library::entries[0].descriptor,eye_gaze::identity(),pe::rig::source_ids[0],nullptr,false));
    compare();
    auto drag=workspace.begin_rotation_edit(workspace.status_snapshot().token(),36,0);CHECK(bool(drag));compare();
    CHECK(workspace.update_rotation_edit(drag,12));compare();
    CHECK(workspace.commit_drag(drag));compare();
    CHECK(workspace.undo(workspace.status_snapshot().token()));compare();
    workspace.release();compare();
}

int main()
{
    rotation_math_cases();math_and_native_cases();workspace_cases();fine_rotation_cases();preserved_outside_range_cases();leg_control_cases();
    slider_transaction_cases();custom_joint_limit_cases();finger_drag_cases();native_root_alignment_cases();
    point_lock_cases();popup_layout_cases();additional_joint_marker_cases();supplemental_chest_cases();leg_segment_cases();
    chest_scale_cases();undo_history_cases();undo_shortcut_cases();
    movable_popup_cases();direct_limit_lock_cases();status_snapshot_cases();
    std::printf("PASS: %u pose editor native/math/lifecycle checks\n",checks);
}
