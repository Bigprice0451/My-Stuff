// Export native-bind gesture inputs for the offline archived-mesh evaluator.
#include "../src/pose_editor.hpp"
#include "../src/native_body_source.generated.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
int main(int argc,char **argv)
{
    if(argc!=2)return 1;
    const std::filesystem::path output=argv[1];
    if(std::filesystem::exists(output))return 2;
    std::filesystem::create_directories(output);
    for(std::size_t index=0;index<hand_poses::presets.size();++index)
    {
        pose_editor::Workspace work;
        if(!work.synchronize({1,native_body::pose_index},&native_body::source,eye_gaze::identity(),native_body::source_id)||
            !work.apply_hand_pose(work.snapshot().token(),hand_poses::Side::both,index))return 3;
        const auto *pose=work.effective_descriptor(work.snapshot().session);
        std::ofstream file(output/(std::string(hand_poses::presets[index].id)+".bin"),std::ios::binary);
        file.write(reinterpret_cast<const char *>(pose->joints),sizeof(pose_editor::Joints));if(!file)return 4;
    }
    std::cout<<"Exported all 18 native-bind gestures without changing the game.\n";
}
