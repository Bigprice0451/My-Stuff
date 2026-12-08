#include "pose_library_bridge.hpp"
#include <cstdio>
#include <fstream>

struct FixtureBackend
{
    int mode=0;
    std::uint64_t started=0;
    pose_library_bridge::State state(){return {true,mode!=1,false,7,-1,0};}
    bool queue(const pose_editor::Record &record,const pose_library_bridge::State &,std::uint64_t,std::uint64_t &serial)
    {
        pose_editor::SourceKey source;
        if(!pose_editor::make_source_key(native_body::source_id,native_body::source,source)||record.source!=source)return false;
        if(mode==2)return false;
        serial=1;started=GetTickCount64();return true;
    }
    void cancel(std::uint64_t){}
    pose_library_bridge::Receipt receipt(std::uint64_t,const pose_library_bridge::State &)
    {
        using R=pose_library_bridge::Receipt;
        if(mode==3)return R::rejected;
        if(mode==4)return R::interrupted;
        if(mode==5||GetTickCount64()-started<200)return R::waiting;
        return R::applied;
    }
};

int main(int argc,char **argv)
{
    if(argc!=3)return 2;
    pose_editor::StoredPose stored;stored.id=1;stored.record.custom=true;stored.record.name="Transport fixture";
    if(!pose_editor::make_source_key(native_body::source_id,native_body::source,stored.record.source))return 3;
    for(std::size_t i=0;i<pose_editor::rig::owned_inputs.size();++i)
        stored.record.owned[i]=native_body::bind_joints[pose_editor::rig::owned_inputs[i]];
    {std::ofstream file(argv[2],std::ios::binary);file<<pose_editor::storage_detail::encode({stored},2);if(!file)return 4;}
    pose_library_bridge::Server<FixtureBackend> server{FixtureBackend{std::atoi(argv[1])},L"UnchartedPhotoStudio.PoseBridge.fixture."};
    server.tick();std::puts("ready");std::fflush(stdout);
    const auto end=GetTickCount64()+30000;
    while(GetTickCount64()<end){server.tick();Sleep(5);}
}
