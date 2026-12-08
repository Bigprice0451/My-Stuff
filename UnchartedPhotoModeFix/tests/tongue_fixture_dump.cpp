// Offline output of the exact runtime maths for independent native/DAZ checks.
#include "../src/tongue_preset.hpp"
#include "../src/native_body_source.generated.hpp"
#include <cstdio>

int wmain(int argc,wchar_t **argv)
{
    if(argc!=3)return 2;
    tongue::file::Snapshot file;tongue::Preset preset;tongue::Prepared prepared;
    if(!tongue::file::read(argv[1],file)||!file.exists||!tongue::decode(file.bytes,preset)||!tongue::prepare(preset.angles,prepared,preset.extension_mm))return 3;
    std::string text="{\"schema\":2,\"native_extension_m\":[";
    tongue::file::append_float(text,prepared.extension.x);text+=',';
    tongue::file::append_float(text,prepared.extension.y);text+=',';
    tongue::file::append_float(text,prepared.extension.z);
    text+="],\"native_deltas_xyzw\":[";
    for(unsigned i=0;i<3;++i)
    {
        if(i)text+=',';text+='[';const auto q=prepared.delta[i];
        const std::array<float,4> values{q.x,q.y,q.z,q.w};
        for(unsigned j=0;j<4;++j){if(j)text+=',';tongue::file::append_float(text,values[j]);}text+=']';
    }
    {
        auto joints=native_body::bind_joints;
        for(unsigned segment:std::array<unsigned,5>{0,3,4,5,6})
        {
            const auto &group=expression_pose::layout::segments[segment];
            std::array<body_pose::JointParams,205> workspace{};
            std::copy_n(joints.data()+group.direct_start,group.direct_count,workspace.data());
            tongue::apply({workspace.data(),group.named_count},segment,prepared);
            std::copy_n(workspace.data(),group.direct_count,joints.data()+group.direct_start);
        }
        text+="],\"posed_joints\":[";
        for(unsigned i=0;i<430;++i)
        {if(i)text+=',';text+='[';for(unsigned j=0;j<12;++j){if(j)text+=',';tongue::file::append_float(text,joints[i].values[j]);}text+=']';}
    }
    text+="]}\n";tongue::file::Snapshot result;
    return tongue::file::commit_bytes(argv[2],{},text,result)?0:4;
}
