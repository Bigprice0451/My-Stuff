// Offline fixture: raw inputs from the original ten native photo expressions.
// No game loading, hooks, or live memory. The Python runner pins input evidence.
#include "../src/native_face_recipe.hpp"
#include "../src/native_face_store.hpp"
#include <cstdio>
#include <fstream>
#include <stdexcept>

using namespace native_face;
static unsigned checks=0;
static void require(bool value,const char *message)
{++checks;if(!value)throw std::runtime_error(message);}
static bool same_recipe(const Recipe &a,const Recipe &b)
{
    // Compare values/float bits, not implementation-defined struct padding.
    return a.fingerprint==b.fingerprint && !std::memcmp(&a.joints,&b.joints,sizeof(a.joints)) &&
        !std::memcmp(&a.material_controls,&b.material_controls,sizeof(a.material_controls));
}
static void rejection_cases(const Recipe &original)
{
    struct Case {unsigned component;float value;expression_pose::JointError error;bool archival;};
    const Case cases[]{
        {0,100000,expression_pose::JointError::scale_range,true},
        {0,.009f,expression_pose::JointError::scale_range,true},
        {1,-1,expression_pose::JointError::scale_range,false},
        {7,2,expression_pose::JointError::non_unit_rotation,true},
        {8,100000,expression_pose::JointError::translation_range,true},
        {10,-10.1f,expression_pose::JointError::translation_range,true},
        {9,INFINITY,expression_pose::JointError::non_finite,false},
        {4,NAN,expression_pose::JointError::non_finite,false},
        {11,100001,expression_pose::JointError::component_magnitude,false},
    };
    for(const auto &test:cases)
    {
        auto bad=original;
        // Identity first so the non-unit case has a known norm independent of
        // which native eye rotation happens to occupy this fixture's slot.
        auto &joint=bad.joints[1];joint.values[4]=joint.values[5]=joint.values[6]=0;joint.values[7]=1;
        joint.values[test.component]=test.value;
        const auto before=bad;const auto checked=validate_replay(bad);
        require(!checked&&checked.input==slots()[1].input&&checked.joint.error==test.error,
                "replay rejects offending input with specific reason");
        require(replay_validation_message(checked).find(std::to_string(slots()[1].input))!=std::string::npos,
                "visible failure text identifies direct input");
        require(valid_recipe(bad)==test.archival,"archival raw acceptance is preserved");
        if(test.archival)
        {
            StoredFace stored{1,"Preserved raw reference","",bad};
            const auto bytes=storage_detail::encode({stored},2);
            std::vector<StoredFace> decoded;std::uint64_t next=0;
            require(static_cast<bool>(storage_detail::decode(bytes,decoded,next)),"raw archive still round trips");
            require(!std::memcmp(&decoded[0].recipe.joints,&bad.joints,sizeof(bad.joints)),
                    "replay rejection never clamps or rewrites archived floats");
        }
        PreparedGeometry output;
        require(prepare_geometry(original,original.fingerprint,output)==PrepareResult::ready,"valid output seed");
        const auto saved=output;ReplayValidation reason;
        require(prepare_geometry(bad,bad.fingerprint,output,&reason)==PrepareResult::invalid_recipe&&!reason,
                "preparation independently revalidates copied recipe");
        require(!std::memcmp(&output,&saved,sizeof(output)),"failed preparation preserves all output bytes");
        require(same_recipe(bad,before),"validation never mutates rejected raw data");
    }
}
int main(int argc,char **argv)
{
    try
    {
        require(argc==2,"expected pinned native fixture path");
        std::ifstream input(argv[1],std::ios::binary);std::uint32_t header[2]{};
        input.read(reinterpret_cast<char *>(header),sizeof(header));
        require(input&&header[0]==0x3152464E&&header[1]==10,"fixture magic and ten frame inventory");
        Recipe first;
        for(unsigned frame=0;frame<10;++frame)
        {
            std::array<Joint,430> raw{};input.read(reinterpret_cast<char *>(raw.data()),sizeof(raw));
            require(static_cast<bool>(input),"complete raw native joint records");
            Recipe recipe;recipe.fingerprint.bind_sha256[0]=1;
            for(std::size_t i=0;i<slots().size();++i)recipe.joints[i]=raw[slots()[i].input];
            const auto before=recipe;PreparedGeometry output;
            require(static_cast<bool>(validate_replay(recipe)),"original native frame passes replay bounds");
            require(prepare_geometry(recipe,recipe.fingerprint,output)==PrepareResult::ready,"original frame prepares unchanged");
            for(std::size_t i=0;i<slots().size();++i)
                require(!std::memcmp(&recipe.joints[i],&output.joints[slots()[i].input],sizeof(Joint)),
                        "native quantized rotations, scales and translations remain byte exact");
            require(same_recipe(recipe,before),"validation preserves complete native recipe");
            if(frame==0)first=recipe;
        }
        require(input.peek()==std::char_traits<char>::eof(),"no trailing fixture payload");
        rejection_cases(first);
        // These remain numerical envelope bounds, not plausible facial poses.
        auto boundary=first;auto &v=boundary.joints[0].values;
        v[0]=.01f;v[1]=10;v[8]=-10;v[9]=10;
        require(static_cast<bool>(validate_replay(boundary)),"existing generated numeric boundaries preserved");
        std::printf("Native face replay: %u checks passed; ten original raw frames and transactional rejection.\n",checks);
        return 0;
    }
    catch(const std::exception &error){std::fprintf(stderr,"%s\n",error.what());return 1;}
}
