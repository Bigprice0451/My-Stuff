#include "../src/native_cinematic_audio.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace
{
unsigned checks=0;
std::array<std::uintptr_t,3> observed{};
unsigned calls=0;
void require(bool ok,const char*why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
std::uint32_t native_queue(void *manager,std::uint32_t id,const void *descriptor)
{observed={reinterpret_cast<std::uintptr_t>(manager),id,reinterpret_cast<std::uintptr_t>(descriptor)};++calls;return id==123?123:0;}
}
namespace native_cinematic_audio
{
struct AudioTestAccess
{
    static void seed(std::uintptr_t base)
    {
        for(const auto&s:Runtime::signatures)std::memcpy(reinterpret_cast<void *>(base+s.rva),s.bytes.data(),s.bytes.size());
        // Complete original23-byte prologue, then its matching stack/register
        // teardown. This tail forwards all three original arguments unchanged.
        const std::uint8_t tail[]{0x48,0x83,0xC4,0x30,0x41,0x5F,0x41,0x5E,0x41,0x5D,0x41,0x5C,0x5F,
            0x48,0xB8,0,0,0,0,0,0,0,0,0xFF,0xE0};
        const auto target=base+Runtime::queue_rva+23;
        std::memcpy(reinterpret_cast<void *>(target),tail,sizeof(tail));
        const auto callback=reinterpret_cast<std::uintptr_t>(&native_queue);
        std::memcpy(reinterpret_cast<void *>(target+15),&callback,sizeof(callback));
    }
    static void executable(std::uintptr_t base)
    {
        for(const auto&s:Runtime::signatures)
        {DWORD old=0;require(VirtualProtect(reinterpret_cast<void *>((base+s.rva)&~std::uintptr_t{0xFFF}),0x1000,PAGE_EXECUTE_READWRITE,&old)!=0,"native guard executable page");}
        FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(base),0x7047000);
    }
    static void scoped(std::uintptr_t base)
    {
        Runtime::Scope scope{};
        std::array<std::uint8_t,48> descriptor{};descriptor[2]=3;descriptor[3]=10;
        const auto target=reinterpret_cast<Runtime::Queue>(base+Runtime::queue_rva);
        auto *manager=reinterpret_cast<void*>(base+Runtime::sound_manager_rva);
        {
            Runtime::Observe observe(scope);
            require(target(manager,123,descriptor.data())==123,"hook preserves successful result");
            require(target(manager,456,descriptor.data())==0,"hook preserves rejected result");
            std::thread foreign([&]{require(target(manager,123,descriptor.data())==123,"other thread remains pass-through during owned observation");});
            foreign.join();
        }
        require(scope.count==2&&!scope.ok(),"only caller TLS requests recorded, rejected queue detected");
        require(scope.calls[0].id==123&&scope.calls[0].result==123&&scope.calls[0].command==10,"exact queue event retained");
        require(scope.calls[1].id==456&&scope.calls[1].result==0,"failed request keeps original sound ID");
        require(observed[0]==reinterpret_cast<std::uintptr_t>(manager)&&observed[1]==123&&observed[2]==reinterpret_cast<std::uintptr_t>(descriptor.data()),"trampoline preserves manager, ID and stack descriptor pointer");
        require(calls==3,"each native request executes exactly once");
    }
};
}
int main()
{
    using namespace native_cinematic_audio;
    constexpr std::size_t size=0x7047000;
    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(base!=0,"private fixture image allocated");AudioTestAccess::seed(base);
    Runtime missing;require(!missing.install(0,size),"missing image rejected");
    Runtime truncated;require(!truncated.install(base,0x2000),"truncated image rejected");
    Runtime nonexec;require(!nonexec.install(base,size),"nonexecutable native bytes rejected");
    AudioTestAccess::executable(base);
    auto *target=reinterpret_cast<std::uint8_t *>(base+0x1B693C0);
    target[0]^=1;Runtime changed;require(!changed.install(base,size),"changed native prefix rejected before hook");target[0]^=1;
    Runtime runtime;require(runtime.install(base,size)&&runtime.installed(),"actual MinHook installs guarded native prologue");
    AudioTestAccess::scoped(base);
    require(runtime.install(base,size),"repeat installation retains original ownership");
    require(!runtime.install(base+1,size),"different image cannot reuse hook");
    // The hook intentionally lives to process exit; never free its target or
    // trampoline while another native caller could still have entered it.
    std::printf("PASS: %u actual native audio queue hook ABI/lifetime checks.\n",checks);
}
