#include "../src/tongue_controls.hpp"
#include "../src/native_body_source.generated.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>

static unsigned checks=0;
static void require(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
int main()
{
    tongue::Prepared prepared;
    require(tongue::prepare({},prepared)&&!prepared.changed,"zero is an exact inactive overlay");
    tongue::Angles angles{};
    for(unsigned bone=0;bone<5;++bone)for(unsigned axis=0;axis<3;++axis)
    {
        angles={};angles[bone][axis]=15;
        require(tongue::prepare(angles,prepared)&&prepared.changed,"every G9 bone and axis accepted");
        float movement=0;
        for(auto q:prepared.delta)movement+=q.x*q.x+q.y*q.y+q.z*q.z;
        require(movement>1e-7f,"each of the fifteen controls has native influence");
    }
    angles={};angles[0][0]=NAN;require(!tongue::prepare(angles,prepared),"NaN rejected");
    angles[0][0]=INFINITY;require(!tongue::prepare(angles,prepared),"infinity rejected");
    angles[0][0]=360001;require(!tongue::prepare(angles,prepared),"representation overflow rejected");
    angles={};require(tongue::prepare(angles,prepared,20)&&prepared.changed&&!prepared.rotated,"extension works without rotation");
    std::array<body_pose::JointParams,72> mouth{};
    for(auto &joint:mouth)joint.values[0]=joint.values[1]=joint.values[2]=joint.values[7]=1;
    const auto native_mouth=mouth;
    require(tongue::apply(mouth,3,prepared),"extension moves the native tongue root");
    require(std::abs(free_camera::dot(prepared.extension,prepared.extension)-.0004f)<1e-8f,"20 mm is exactly 0.02 game metres");
    for(unsigned joint=0;joint<mouth.size();++joint)for(unsigned lane=0;lane<12;++lane)
        if(joint!=1||lane<8||lane>10)require(mouth[joint].values[lane]==native_mouth[joint].values[lane],"extension preserves jaw, face, rotations, bone lengths and padding");
    require(!tongue::prepare(angles,prepared,-1)&&!tongue::prepare(angles,prepared,101)&&!tongue::prepare(angles,prepared,NAN),"invalid extension rejected");
    std::mt19937 random(73119);std::uniform_real_distribution<float> distribution(-35,35);
    for(unsigned trial=0;trial<300;++trial)
    {
        for(auto &bone:angles)for(auto &value:bone)value=distribution(random);
        require(tongue::prepare(angles,prepared),"nonsingular combined five-bone articulation");
        for(unsigned segment:std::array<unsigned,5>{0,3,4,5,6})
        {
            std::array<body_pose::JointParams,205> workspace{};
            for(auto &joint:workspace){joint.values[0]=joint.values[1]=joint.values[2]=joint.values[7]=1;}
            // A non-neutral current tongue: additive edits must preserve its
            // connection lengths, nonuniform scales and all padding bytes.
            for(unsigned local=0;local<workspace.size();++local)
            {workspace[local].values[2]=1.1f;workspace[local].values[8]=.004f*local;workspace[local].values[3]=17;workspace[local].values[11]=19;}
            const auto before=workspace;
            const auto count=expression_pose::layout::segments[segment].named_count;
            require(tongue::apply({workspace.data(),count},segment,prepared)==(segment==3),"resting edit changes only tongue segment");
            for(unsigned local=0;local<workspace.size();++local)
                for(unsigned lane=0;lane<12;++lane)
                    if(segment!=3||local<1||local>3||lane<4||lane>7)
                        require(workspace[local].values[lane]==before[local].values[lane],"every nonrotation tongue lane and unrelated input preserved");
            if(segment==3)for(unsigned local=1;local<=3;++local)
                require(bool(expression_pose::validate_joint_input(workspace[local])),"result remains a positive unit SQT");
            workspace=before;
            tongue::Prepared idle;tongue::prepare({},idle);
            require(!tongue::apply({workspace.data(),count},segment,idle)&&!std::memcmp(workspace.data(),before.data(),sizeof(workspace)),"reset exact without baseline replay");
        }
    }
    std::printf("Tongue controls: %u checks passed\n",checks);
}
