#include <Windows.h>
#include <MinHook.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
static MH_STATUS WINAPI fake_initialize();
static MH_STATUS WINAPI fake_create(LPVOID,LPVOID,LPVOID *);
static MH_STATUS WINAPI fake_remove(LPVOID);
static MH_STATUS WINAPI fake_queue_enable(LPVOID);
static MH_STATUS WINAPI fake_queue_disable(LPVOID);
static MH_STATUS WINAPI fake_apply();
static MH_STATUS WINAPI fake_disable(LPVOID);
#define MH_Initialize fake_initialize
#define MH_CreateHook fake_create
#define MH_RemoveHook fake_remove
#define MH_QueueEnableHook fake_queue_enable
#define MH_QueueDisableHook fake_queue_disable
#define MH_ApplyQueued fake_apply
#define MH_DisableHook fake_disable
#include "../src/native_character_refresh.hpp"

static std::uintptr_t image=0;
static int failed_create=-1,failed_queue=-1,failed_apply=-1,apply_calls=0;
static std::array<bool,7> created{},enabled{},queued{};
static void require(bool value,const char *text)
{if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
static std::size_t index(LPVOID at)
{
    for(std::size_t i=0;i<7;++i)if(reinterpret_cast<std::uintptr_t>(at)==image+native_character_refresh::layout::signatures[i].rva)return i;
    require(false,"unexpected hook target");return 0;
}
static MH_STATUS WINAPI fake_initialize(){return MH_OK;}
static MH_STATUS WINAPI fake_create(LPVOID at,LPVOID,LPVOID *original)
{
    const auto i=index(at);if(static_cast<int>(i)==failed_create)return MH_ERROR_MEMORY_ALLOC;
    created[i]=true;*original=at;return MH_OK;
}
static MH_STATUS WINAPI fake_remove(LPVOID at){created[index(at)]=false;return MH_OK;}
static MH_STATUS WINAPI fake_queue_enable(LPVOID at)
{
    const auto i=index(at);if(static_cast<int>(i)==failed_queue)return MH_ERROR_MEMORY_PROTECT;
    require(created[i],"activation requires prepared trampoline");queued[i]=true;return MH_OK;
}
static MH_STATUS WINAPI fake_queue_disable(LPVOID at){queued[index(at)]=false;return MH_OK;}
static MH_STATUS WINAPI fake_apply()
{
    for(std::size_t i=0;i<7;++i)
    {
        if(apply_calls==0&&static_cast<int>(i)==failed_apply){++apply_calls;return MH_ERROR_MEMORY_PROTECT;}
        enabled[i]=queued[i];
    }
    ++apply_calls;return MH_OK;
}
static MH_STATUS WINAPI fake_disable(LPVOID at){enabled[index(at)]=false;return MH_OK;}
int main(int argc,char **argv)
{
    require(argc==3,"failure kind and index required");const int point=std::atoi(argv[2]);require(point>=0&&point<7,"bounded failure point");
    if(std::strcmp(argv[1],"create")==0)failed_create=point;
    else if(std::strcmp(argv[1],"queue")==0)failed_queue=point;
    else if(std::strcmp(argv[1],"apply")==0)failed_apply=point;
    else require(false,"known failure kind");
    image=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x4100000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(image!=0,"private fixture allocation");
    for(const auto &s:native_character_refresh::layout::signatures)
        std::memcpy(reinterpret_cast<void *>(image+s.rva),s.bytes.data(),s.bytes.size());
    std::memcpy(reinterpret_cast<void *>(image+native_character_refresh::layout::first_publication_return-10),
        native_character_refresh::layout::publication_call.data(),10);
    for(const auto &s:native_character_refresh::layout::signatures)
    {
        DWORD old=0;
        require(VirtualProtect(reinterpret_cast<void *>((image+s.rva)&~std::uintptr_t{0xfff}),0x1000,PAGE_EXECUTE_READ,&old)!=0,
            "guarded executable fixture");
    }
    DWORD old=0;require(VirtualProtect(reinterpret_cast<void *>(image+0x1782000),0x1000,PAGE_EXECUTE_READ,&old)!=0,"publication call guard");
    native_character_refresh::Runtime r;
    require(!r.install(image,0x4100000)&&!r.installed(),"injected partial failure leaves readiness closed");
    for(auto value:enabled)require(!value,"every partially enabled hook rolled back");
    for(auto value:queued)require(!value,"no latent queued enable remains");
    if(failed_create>=0)for(auto value:created)require(!value,"never-enabled prepared hooks removed");
    else for(auto value:created)require(value,"possibly entered trampoline stays pinned and valid");
    std::puts("PASS: partial hook failure rolled back without dangling trampoline or readiness.");
}
