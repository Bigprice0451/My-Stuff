#include "../src/retained_breast_scale.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace retained_breast_scale;
static unsigned checks=0,calls=0,owner_calls=0;
static bool accept_owner=true,change_owner=false;
static std::uintptr_t expected_hierarchy=0,expected_root=0;
static Joints observed{};
static void require(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
static bool owner(std::uintptr_t hierarchy,std::uintptr_t root)
{++owner_calls;return accept_owner&&(!change_owner||owner_calls==1)&&hierarchy==expected_hierarchy&&root==expected_root;}
template<class Buffer,class T> static void put(Buffer &buffer,std::size_t offset,T value)
{std::memcpy(buffer.data()+offset,&value,sizeof(value));}
static void *original(void *result,void *processing)
{
    ++calls;
    Joints *input=nullptr;
    std::memcpy(&input,static_cast<std::uint8_t *>(processing)+0x50,sizeof(input));
    observed=*input;
    for(std::size_t i=89;i<input->size();++i)(*input)[i].values[8]=float(i);
    return result;
}
static unsigned downstream_calls=0;
static void *downstream(void *result,void *processing,Runtime::Evaluator next)
{++downstream_calls;return next(result,processing);}

int main()
{
    Joints baseline{};
    for(auto &j:baseline){j.values[0]=j.values[1]=j.values[2]=j.values[7]=1;}
    baseline[50].values[0]=baseline[50].values[1]=baseline[50].values[2]=1.2f;
    Runtime runtime;
    runtime.configure(owner,downstream);
    require(!runtime.setting().enabled,"default off");
    require(runtime.set({true,{1.25f,.8f}}),"independent factors accepted");
    const auto setting=runtime.setting();
    require(setting.factors==std::array<float,2>{1.25f,.8f},"one coherent pair");
    for(float bad:{0.f,-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
    {
        require(!runtime.set({true,{bad,1}}),"invalid preference rejected");
        require(runtime.setting().factors==setting.factors,"failure preserves previous setting");
    }
    auto invalid=baseline;
    invalid[50].values[0]=100;
    const auto before=invalid;
    require(!apply(invalid,{true,{1.5f,2}}),"invalid final native scale rejected");
    require(std::memcmp(&invalid,&before,sizeof(invalid))==0,"both sides atomic on validation failure");

    alignas(16) std::array<std::uint8_t,256> hierarchy{},context{},processing{};
    expected_hierarchy=reinterpret_cast<std::uintptr_t>(hierarchy.data());
    expected_root=0x12345678;
    put(hierarchy,0x2C,std::uint32_t{64});
    hierarchy[64+0x10]=205;hierarchy[64+0x12]=89;
    put(context,0x10,expected_root);
    put(processing,0x28,expected_hierarchy);
    put(processing,8,reinterpret_cast<std::uintptr_t>(context.data()));
    put(processing,0x38,expected_hierarchy+64);
    Joints inputs=baseline;
    put(processing,0x50,&inputs);
    const auto verify_unowned=[&]
    {
        for(std::size_t joint=0;joint<89;++joint)
            for(unsigned component=0;component<12;++component)
                if(!((joint==49||joint==50)&&component<3))
                    require(observed[joint].values[component]==baseline[joint].values[component],"other inputs unchanged");
        require(std::memcmp(inputs.data(),baseline.data(),89*sizeof(body_pose::JointParams))==0,"persistent direct input cache unchanged");
        Joints *restored=nullptr;std::memcpy(&restored,processing.data()+0x50,sizeof(restored));
        require(restored==&inputs,"input pointer restored");
        for(unsigned i=89;i<205;++i)require(inputs[i].values[8]==float(i),"generated tail retained");
    };
    for(unsigned repeat=0;repeat<8;++repeat)
    {
        owner_calls=0;
        require(runtime.invoke(&runtime,processing.data(),original)==&runtime,"return value preserved");
        require(calls==repeat+1&&downstream_calls==calls,"original and downstream called exactly once");
        for(unsigned axis=0;axis<3;++axis)
        {
            require(observed[49].values[axis]==1.25f,"left is baseline times ratio without accumulation");
            require(observed[50].values[axis]==1.2f*.8f,"right retains its native baseline");
        }
        verify_unowned();
    }
    for(unsigned test=0;test<5;++test)
    {
        owner_calls=0;accept_owner=test!=0;change_owner=test==1;
        hierarchy[64+0x12]=test==2?88:89;
        put(context,0x10,test==3?expected_root+1:expected_root);
        if(test==4)require(runtime.set({}),"clear setting");
        runtime.invoke(nullptr,processing.data(),original);
        require(observed[49].values[0]==1&&observed[50].values[0]==1.2f,"owner, shape or disabled guard passes native inputs through");
        if(test==4)require(owner_calls==0,"disabled path performs no owner reads");
        verify_unowned();
    }
    require(runtime.applied()==8,"only complete guarded evaluations counted");
    std::printf("%u retained breast scale checks passed.\n",checks);
}
