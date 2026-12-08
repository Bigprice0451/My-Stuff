#include "../src/cloth_pose_math.hpp"
#include "../src/cloth_pose_mapping.generated.hpp"
#include "../src/eye_gaze_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

static void require(bool value,const char *reason)
{ if(!value) { std::fprintf(stderr,"FAIL: %s\n",reason); std::exit(1); } }
static cloth_pose::Affine rows(const eye_gaze::Matrix &matrix)
{
    cloth_pose::Affine result;
    for(unsigned r=0;r<3;++r) for(unsigned c=0;c<4;++c) result.values[r*4+c]=matrix.values[c*4+r];
    return result;
}
int main()
{
    unsigned checks=0;
    for(unsigned sample=0;sample<1000;++sample)
    {
        const float angle=sample*0.073f;
        body_pose::JointParams root{{1.2f,1.2f,1.2f,123,std::sin(angle/2),0,0,std::cos(angle/2),0.4f,1.1f,-0.2f,456}};
        body_pose::JointParams child{{0.9f,1.1f,1.3f,123,0,std::sin(angle/2),0,std::cos(angle/2),0.2f,-0.7f,0.4f,456}};
        eye_gaze::Matrix r,c;
        require(eye_gaze::local_matrix(root,r)&&eye_gaze::local_matrix(child,c),"valid native params");
        const auto world=rows(eye_gaze::multiply(r,c));
        cloth_pose::Affine relative;
        require(cloth_pose::relative_affine(rows(r),world,relative),"full affine root inverse");
        auto converted=child;
        require(cloth_pose::affine_joint(relative,converted),"orthogonal native transform decomposes");
        require(converted.values[3]==123 && converted.values[11]==456,"padding preserved");
        eye_gaze::Matrix actual;
        require(eye_gaze::local_matrix(converted,actual),"converted native quaternion valid");
        for(unsigned i=0;i<16;++i) { require(std::abs(actual.values[i]-c.values[i])<0.00002,"relative roundtrip"); ++checks; }
    }
    cloth_pose::Affine singular{}, output;
    body_pose::JointParams padded{{1,1,1,0,0,0,0,1,2,3,4,0}};
    const std::uint32_t opaque=0xFFFFFFFF;
    std::memcpy(&padded.values[3],&opaque,4);std::memcpy(&padded.values[11],&opaque,4);
    const auto original=padded;
    require(cloth_pose::joint_affine(padded,output),"live native NaN padding does not reject a valid transform");
    require(cloth_pose::affine_joint(output,padded),"padded transform roundtrip");
    require(!std::memcmp(&padded.values[3],&original.values[3],4)&&!std::memcmp(&padded.values[11],&original.values[11],4),"opaque padding bytes preserved exactly");
    for(unsigned i=0;i<12;++i)if(i!=3&&i!=11)
    {
        auto invalid=padded;invalid.values[i]=std::numeric_limits<float>::quiet_NaN();
        require(!cloth_pose::joint_affine(invalid,output),"nonfinite actual transform component still rejected");
    }
    require(!cloth_pose::relative_affine(singular,singular,output),"singular root rejected");
    auto shear=rows(eye_gaze::identity()); shear.values[1]=0.1;
    body_pose::JointParams target{};
    require(!cloth_pose::affine_joint(shear,target),"unrepresentable shear rejected");
    auto mirror=rows(eye_gaze::identity()); mirror.values[0]=-1;
    require(!cloth_pose::affine_joint(mirror,target),"reflection rejected");
    float solved[16]{1,0,0,3,0,1,0,4,0,0,1,5,2,3,4,99};
    require(cloth_pose::solved_affine(solved,output),"native solved format");
    require(output.values[0]==2 && output.values[5]==3 && output.values[10]==4 && output.values[3]==3 && output.values[7]==4 && output.values[11]==5,"translation not scaled by W");
    solved[5]=std::numeric_limits<float>::quiet_NaN();
    require(!cloth_pose::solved_affine(solved,output),"nonfinite solved output rejected");
    unsigned followers=0;
    for(const auto &rig:cloth_pose::mapping::rigs)
    {
        require(rig.followers<rig.count && rig.parent[0]==0,"sim joints omitted and root explicit");
        followers+=rig.followers-1;
        for(unsigned i=0;i<rig.followers;++i) require(rig.parent[i]<651,"parent named index bounded");
    }
    require(followers==154,"current three-rig coverage");
    std::printf("Cloth transform math: %u roundtrip components, singular/shear/reflection guards and three generated maps passed.\n",checks);
}
