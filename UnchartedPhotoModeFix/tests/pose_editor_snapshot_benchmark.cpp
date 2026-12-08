// Standalone CPU benchmark; never opens or writes to the game. Keep both paths
// so a maintainer can distinguish status polling from full handle evaluation.
#include "../src/pose_editor.hpp"
#include "../src/body_pose_library.generated.hpp"
#include <chrono>
#include <cstdio>
#include <memory>

int main()
{
    auto workspace=std::make_unique<pose_editor::Workspace>();
    if(!workspace->synchronize({1,0},body_pose::library::entries[0].descriptor,eye_gaze::identity(),"benchmark"))return 1;
    constexpr unsigned iterations=2000;
    std::uint64_t checksum=0;
    const auto measure=[&](auto read)
    {
        const auto start=std::chrono::steady_clock::now();
        for(unsigned i=0;i<iterations;++i)checksum+=read();
        return std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/iterations;
    };
    const double full=measure([&]{const auto s=workspace->snapshot();return s.revision+unsigned(s.handles[0].world.y*10000);});
    const double status=measure([&]{return workspace->status_snapshot().revision;});
    std::printf("Full handle snapshot: %.3f us; status: %.3f us; checksum: %llu\n",full,status,static_cast<unsigned long long>(checksum));
}
