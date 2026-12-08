#include "../src/accessory_pose.hpp"
#include <cstdio>
#include <cstdlib>

static void require(bool value,const char *why){if(!value){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
int main()
{
    std::array<body_pose::JointParams,109> original{};
    for(unsigned i=0;i<original.size();++i)
    {
        auto &j=original[i];j.values[0]=j.values[1]=j.values[2]=j.values[7]=1;
        j.values[8]=float(i)*.01f;j.values[3]=123;j.values[11]=456;
    }
    accessory::Shape shape;const auto identity=accessory::identity;
    require(shape.capture(identity,identity,identity,original,82),"capture flat rig");
    std::array<float,16> frame{};
    for(unsigned iteration=0;iteration<120;++iteration)
    {
        auto scratch=original;accessory::Offset offset;offset.translation={.12f,-.2f,.03f};offset.rotation={float(iteration),-20,36};
        accessory::Affine expected;require(accessory::offset_matrix(offset,expected),"valid offset");
        require(shape.transform(identity,identity,offset,scratch,frame),"absolute offset works");
        accessory::Affine root,output;
        require(cloth_pose::joint_affine(scratch[0],root)&&accessory::frame_affine(frame,output),"valid native/frame formats");
        for(unsigned j=0;j<12;++j)require(std::abs(root.values[j]-output.values[j])<1e-6,"followers and simulated output use identical rigid delta");
        for(unsigned j=1;j<109;++j)require(!std::memcmp(&scratch[j],&original[j],sizeof(scratch[j])),"captured locals and simulated inputs unchanged");
        require(scratch[0].values[3]==123&&scratch[0].values[11]==456,"native root padding exact");
    }
    auto scratch=original;
    require(shape.transform(identity,identity,{},scratch,frame),"reset");
    require(!std::memcmp(scratch.data(),original.data(),sizeof(scratch)),"120 edits never mutate the captured baseline");
    accessory::Offset bad;bad.translation[0]=NAN;
    require(!shape.transform(identity,identity,bad,scratch,frame),"invalid placement rejected");
    auto singular=identity;singular.values[0]=0;
    require(!shape.transform(singular,identity,{},scratch,frame),"singular object rejected");
    // Moving the character object and its anchor together must cancel in model
    // space; otherwise every teleport would apply the same delta twice.
    accessory::Offset moved;moved.translation={10,2,-4};moved.rotation={30,80,-25};
    accessory::Affine world;require(accessory::offset_matrix(moved,world),"character placement");
    require(shape.transform(world,world,{},scratch,frame),"whole-character movement");
    for(unsigned j=0;j<16;++j)require(std::abs(frame[j]-accessory::frame_storage(identity)[j])<1e-6,"object and anchor motion cancel exactly once");
    std::puts("Accessory pose: 120 absolute transforms, reset, coherent followers/GPU frame, padding and invalid input checks passed.");
}
