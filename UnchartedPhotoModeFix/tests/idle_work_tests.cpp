#include "diagnostic_history.hpp"
#include "pose_editor.hpp"
#include "body_pose_library.generated.hpp"
#include <cstdlib>
#include <bit>
#include <iostream>
#include <new>

// Count actual heap work in the production idle drain, not a model of it.
// The same fixture can be compiled against an immutable earlier source tree.
static std::atomic<bool> count_allocations{false};
static std::atomic<std::uint64_t> allocations{0};
void *operator new(std::size_t size)
{
    if(count_allocations.load(std::memory_order_relaxed))allocations.fetch_add(1,std::memory_order_relaxed);
    if(void *result=std::malloc(size?size:1))return result;
    throw std::bad_alloc();
}
void *operator new[](std::size_t size){return ::operator new(size);}
void operator delete(void *value)noexcept{std::free(value);}
void operator delete[](void *value)noexcept{std::free(value);}
void operator delete(void *value,std::size_t)noexcept{std::free(value);}
void operator delete[](void *value,std::size_t)noexcept{std::free(value);}

static void require(bool value,const char *message)
{if(!value){std::cerr<<message<<'\n';std::exit(1);}}
static double microseconds()
{
    LARGE_INTEGER stamp{},frequency{};
    QueryPerformanceCounter(&stamp);QueryPerformanceFrequency(&frequency);
    return double(stamp.QuadPart)*1000000.0/double(frequency.QuadPart);
}
static volatile std::uint64_t checksum=0;
int main(int argc,char **argv)
{
    require(argc>=2,"Supply a new isolated output directory");
    const std::filesystem::path output(argv[1]);
    require(!std::filesystem::exists(output),"Never overwrite fixture evidence");
    diagnostic_history::Recorder history;
    history.configure(output,nullptr);history.drain();
    constexpr unsigned iterations=20000;
    count_allocations.store(true);
    const auto begin=microseconds();
    for(unsigned i=0;i<iterations;++i)history.drain();
    const auto idle_us=microseconds()-begin;
    count_allocations.store(false);
    const auto idle_allocations=allocations.load();
    if(argc==3)require(idle_allocations==0,"Idle history drain must not allocate");

    pose_editor::Workspace editor;
    require(editor.synchronize({7,0},body_pose::library::entries[0].descriptor,
        eye_gaze::identity(),pose_editor::rig::source_ids[0]),"Fixture pose must be valid");
    const auto full=editor.snapshot();const auto status=editor.status_snapshot();
    require(full.available==status.available&&full.dragging==status.dragging&&
        full.session==status.session&&full.revision==status.revision&&full.undo_depth==status.undo_depth,
        "Status must retain full snapshot command identity");
    const auto full_begin=microseconds();
    for(unsigned i=0;i<iterations;++i)
    {const auto value=editor.snapshot();checksum=checksum+value.revision+std::bit_cast<std::uint32_t>(value.handles[0].world.x);}
    const auto full_us=microseconds()-full_begin;
    const auto status_begin=microseconds();
    for(unsigned i=0;i<iterations;++i)
    {const auto value=editor.status_snapshot();checksum=checksum+value.revision;}
    const auto status_us=microseconds()-status_begin;
    std::cout<<"{\"iterations\":"<<iterations<<",\"idle_history_allocations\":"<<idle_allocations
        <<",\"idle_history_us\":"<<idle_us<<",\"full_editor_snapshot_us\":"<<full_us
        <<",\"editor_status_us\":"<<status_us<<",\"scope\":\"isolated CPU fixture, not game frame times\"}\n";
}
