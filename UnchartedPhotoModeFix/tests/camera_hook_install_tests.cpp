#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include "../src/native_focus_pause_patch.hpp"
#include "camera_startup_declarations.inc"

void photo_mode_update_hook() {}
void *manual_camera_update_hook(void *,void *out,const void *) { return out; }

namespace fixture
{
std::size_t checks=0;
std::string scenario;
void require(bool condition,const char *message)
{
    ++checks;
    if(!condition) { std::cerr<<scenario<<": "<<message<<'\n'; std::exit(1); }
}
struct Thread
{
    DWORD id=0,process=7;
    std::uintptr_t rip=0;
    unsigned initial=0,suspends=0,resumes=0;
    bool opened=false,closed=false;
    DWORD exit_code=STILL_ACTIVE;
    bool fail_exit_query=false,exit_during_context=false;
    unsigned exit_queries=0;
};
struct Region { std::uintptr_t rva; std::vector<std::uint8_t> bytes; };
struct Protection { void *address=nullptr; std::size_t size=0; DWORD previous=0; bool active=false; };
std::vector<std::uint8_t> image(native_focus_pause::image_size,0xA5);
std::vector<Region> originals;
std::vector<Thread> threads;
std::array<Protection,5> protections{};
std::size_t cursor=0,opens=0,suspends=0,contexts=0,acquires=0,restores=0,flushes=0;
std::size_t snapshots=0;
int fail_open=0,fail_suspend=0,fail_context=0,fail_protection=0;
bool fail_snapshot=false,fail_first=false,fail_next=false,fail_pin=false,fail_allocate=false;
bool fail_trampoline_flush=false,fail_second_read=false,pinned=false,snapshot_open=false;
bool fail_initial_read=false,fail_second_snapshot=false,fail_second_first=false,fail_second_next=false,new_worker=false;
bool reuse_terminated_id=false;
bool mutation_after_suspend=false,committed=false;
std::uintptr_t mutation_rva=0;
DWORD last_error=ERROR_SUCCESS;
std::size_t reads=0;
void *allocation=nullptr;
constexpr std::array<std::uintptr_t,6> patch_rvas{0xC149A0,0xC15611,0xC156B0,0x288FF7,0x28903E,0x82E87A};
constexpr std::array<std::size_t,6> patch_sizes{19,5,5,7,7,2};

void unchanged()
{
    for(const auto &region:originals)
        for(std::size_t index=0;index<region.bytes.size();++index)
        {
            auto expected=region.bytes[index];
            if(mutation_after_suspend && region.rva+index==mutation_rva)expected^=1;
            require(image[region.rva+index]==expected,"native bytes/slot changed before commit or on rejection");
        }
}
Thread &thread(HANDLE handle)
{
    const auto index=reinterpret_cast<std::uintptr_t>(handle)-0x1000;
    require(index<threads.size(),"invalid fake thread handle");
    return threads[index];
}
void all_suspended()
{
    for(const auto &entry:threads)
        if(entry.process==7 && entry.id!=1)
            require(entry.opened && !entry.closed &&
                    (entry.suspends==entry.resumes+1 || (entry.exit_code!=STILL_ACTIVE && entry.exit_queries>0)),
                    "native publication without every enrolled thread suspended");
}
void originals_ready()
{
    require(allocation && g_photo_update_trampoline==allocation &&
        reinterpret_cast<void *>(g_original_photo_mode_update)==allocation,
        "published Photo hook has no live trampoline");
    require(reinterpret_cast<std::uintptr_t>(g_original_manual_camera_update)==g_game_base+manual_camera_update_rva,
        "published manual hook has no original");
    require(g_get_camera_manager && g_enable_manual_camera && g_disable_manual_camera,"native helper originals absent");
}
DWORD current_process() { return 7; }
DWORD current_thread() { return 1; }
HANDLE process() { return reinterpret_cast<HANDLE>(7); }
DWORD error() { return last_error; }
HANDLE snapshot(DWORD flags,DWORD id)
{
    require(flags==TH32CS_SNAPTHREAD && id==0,"snapshot arguments");
    unchanged();
    ++snapshots;
    if(fail_snapshot || (snapshots==2 && fail_second_snapshot))return INVALID_HANDLE_VALUE;
    if(snapshots==2 && new_worker)threads.push_back({12345,7});
    if(snapshots==2 && reuse_terminated_id)threads.push_back({threads[2].id,7});
    snapshot_open=true;
    return reinterpret_cast<HANDLE>(0x777);
}
void copy_entry(THREADENTRY32 *out)
{
    require(out->dwSize==sizeof(*out),"thread entry size");
    out->th32ThreadID=threads[cursor].id;
    out->th32OwnerProcessID=threads[cursor].process;
}
BOOL first(HANDLE,THREADENTRY32 *out)
{
    if(fail_first || (snapshots==2 && fail_second_first)) { last_error=ERROR_ACCESS_DENIED; return FALSE; }
    if(threads.empty()) { last_error=ERROR_NO_MORE_FILES; return FALSE; }
    cursor=0; copy_entry(out); return TRUE;
}
BOOL next(HANDLE,THREADENTRY32 *out)
{
    if((fail_next || (snapshots==2 && fail_second_next)) && cursor==2)
    { last_error=ERROR_ACCESS_DENIED; return FALSE; }
    do { ++cursor; } while(cursor<threads.size() && snapshots==2 && threads[cursor].exit_code!=STILL_ACTIVE);
    if(cursor==threads.size()) { last_error=ERROR_NO_MORE_FILES; return FALSE; }
    copy_entry(out); return TRUE;
}
HANDLE open(DWORD access,BOOL inherit,DWORD id)
{
    require(access==(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_LIMITED_INFORMATION) &&
        !inherit,"thread rights/context access");
    if(++opens==static_cast<std::size_t>(fail_open))return nullptr;
    for(std::size_t index=0;index<threads.size();++index)
        if(threads[index].id==id)
        {
            require(id!=1 && threads[index].process==7,"current or foreign thread enrolled");
            threads[index].opened=true;
            return reinterpret_cast<HANDLE>(0x1000+index);
        }
    require(false,"unknown thread ID"); return nullptr;
}
BOOL close(HANDLE handle)
{
    if(handle==reinterpret_cast<HANDLE>(0x777))
    { require(snapshot_open,"snapshot closed twice"); snapshot_open=false; return TRUE; }
    auto &entry=thread(handle);
    require(entry.opened && !entry.closed,"thread handle closed twice");
    require(entry.suspends==entry.resumes,"thread closed while our suspension remains");
    entry.closed=true; return TRUE;
}
DWORD suspend(HANDLE handle)
{
    unchanged();
    auto &entry=thread(handle);
    if(++suspends==static_cast<std::size_t>(fail_suspend) || entry.exit_code!=STILL_ACTIVE)
        return static_cast<DWORD>(-1);
    const auto previous=entry.initial+entry.suspends-entry.resumes;
    ++entry.suspends;
    if(mutation_rva && suspends==2)
    { image[mutation_rva]^=1; mutation_after_suspend=true; }
    return previous;
}
DWORD resume(HANDLE handle)
{
    auto &entry=thread(handle);
    require(entry.suspends>entry.resumes,"resumed a thread we did not suspend");
    if(committed)originals_ready();else unchanged();
    ++entry.resumes;
    return entry.initial+entry.suspends-entry.resumes+1;
}
BOOL context(HANDLE handle,CONTEXT *out)
{
    auto &entry=thread(handle);
    require(out->ContextFlags==CONTEXT_CONTROL,"control context flags");
    require(entry.suspends==entry.resumes+1,"context queried before suspension");
    if(++contexts==static_cast<std::size_t>(fail_context))return FALSE;
    if(entry.exit_during_context) { entry.exit_code=0; return FALSE; }
    out->Rip=entry.rip; return TRUE;
}
BOOL exit_code(HANDLE handle,DWORD *out)
{
    auto &entry=thread(handle);
    ++entry.exit_queries;
    if(entry.fail_exit_query)return FALSE;
    *out=entry.exit_code; return TRUE;
}
BOOL pin(DWORD flags,LPCWSTR address,HMODULE *out)
{
    unchanged();
    require(suspends==0,"module pin could wait for loader while threads suspended");
    require(flags==(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN) &&
        address==reinterpret_cast<LPCWSTR>(&photo_mode_update_hook),"module pin arguments");
    if(fail_pin)return FALSE;
    pinned=true; *out=reinterpret_cast<HMODULE>(0x888); return TRUE;
}
void *allocate(void *address,SIZE_T size,DWORD flags,DWORD protection)
{
    require(pinned && !address && flags==(MEM_COMMIT|MEM_RESERVE) &&
        protection==PAGE_EXECUTE_READWRITE,"trampoline allocation arguments/order");
    if(fail_allocate)return nullptr;
    allocation=std::malloc(size); require(allocation!=nullptr,"fixture allocation");
    std::memset(allocation,0xBC,size); return allocation;
}
BOOL free_allocation(void *address,SIZE_T size,DWORD flags)
{
    require(!committed && address==allocation && size==0 && flags==MEM_RELEASE,"freeing a published/wrong trampoline");
    unchanged(); std::free(allocation); allocation=nullptr; return TRUE;
}
BOOL read(HANDLE,const void *address,void *out,SIZE_T size,SIZE_T *copied)
{
    ++reads;
    if(fail_initial_read || (fail_second_read && reads>std::size(native_focus_pause::guards)))return FALSE;
    const auto offset=reinterpret_cast<std::uintptr_t>(address)-g_game_base;
    require(offset<image.size() && size<=image.size()-offset,"read outside fixture image");
    std::memcpy(out,address,size); *copied=size; return TRUE;
}
BOOL protect(void *address,SIZE_T size,DWORD protection,DWORD *old)
{
    if(protection==PAGE_EXECUTE_READWRITE || protection==PAGE_READWRITE)
    {
        unchanged(); all_suspended();
        std::size_t expected_contexts=0;
        for(const auto &entry:threads)if(entry.suspends)++expected_contexts;
        require(pinned && contexts==expected_contexts && snapshots==2,
            "protection attempted before pin/context/enrollment validation");
        const auto index=acquires++;
        require(index<protections.size(),"too many writable regions");
        constexpr std::array<std::uintptr_t,5> rvas{photo_mode_update_rva,0xC15611,0x288FF7,
            native_focus_pause::patch_rva,manual_camera_vtable_slot_rva};
        constexpr std::array<std::size_t,5> sizes{expected_photo_update_prologue.size(),0xC156B0-0xC15611+5,
            0x289045-0x288FF7,1,sizeof(void *)};
        require(reinterpret_cast<std::uintptr_t>(address)==g_game_base+rvas[index] && size==sizes[index] &&
            protection==(index==4?PAGE_READWRITE:PAGE_EXECUTE_READWRITE),"wrong patch protection address/extent/type");
        if(acquires==static_cast<std::size_t>(fail_protection))return FALSE;
        *old=index==4?PAGE_READONLY:PAGE_EXECUTE_READ;
        protections[index]={address,size,*old,true};
        return TRUE;
    }
    ++restores;
    for(auto &region:protections)
        if(region.active && region.address==address && region.size==size && region.previous==protection)
        { region.active=false; *old=PAGE_EXECUTE_READWRITE; return TRUE; }
    require(false,"invalid/double protection restore"); return FALSE;
}
BOOL flush(HANDLE,const void *address,SIZE_T)
{
    ++flushes;
    if(address==allocation)return fail_trampoline_flush?FALSE:TRUE;
    require(pinned && acquires==5 && !fail_protection,"native code written before all target pages prepared");
    all_suspended(); originals_ready(); committed=true; return TRUE;
}
}

// Redirect only calls made by the real extracted production functions.
#define GetCurrentProcessId fixture::current_process
#define GetCurrentThreadId fixture::current_thread
#define GetCurrentProcess fixture::process
#define GetLastError fixture::error
#define CreateToolhelp32Snapshot fixture::snapshot
#define Thread32First fixture::first
#define Thread32Next fixture::next
#define OpenThread fixture::open
#define CloseHandle fixture::close
#define SuspendThread fixture::suspend
#define ResumeThread fixture::resume
#define GetThreadContext fixture::context
#define GetExitCodeThread fixture::exit_code
#define GetModuleHandleExW fixture::pin
#define VirtualAlloc fixture::allocate
#define VirtualFree fixture::free_allocation
#define ReadProcessMemory fixture::read
#define VirtualProtect fixture::protect
#define FlushInstructionCache fixture::flush
#include "camera_startup_source.inc"
#undef GetCurrentProcessId
#undef GetCurrentThreadId
#undef GetCurrentProcess
#undef GetLastError
#undef CreateToolhelp32Snapshot
#undef Thread32First
#undef Thread32Next
#undef OpenThread
#undef CloseHandle
#undef SuspendThread
#undef ResumeThread
#undef GetThreadContext
#undef GetExitCodeThread
#undef GetModuleHandleExW
#undef VirtualAlloc
#undef VirtualFree
#undef ReadProcessMemory
#undef VirtualProtect
#undef FlushInstructionCache

namespace fixture
{
void reset(const std::string &name)
{
    scenario=name;
    if(allocation)std::free(allocation);
    allocation=nullptr;
    for(const auto &region:originals)std::memcpy(image.data()+region.rva,region.bytes.data(),region.bytes.size());
    threads={{1,7},{88,99},{2,7},{3,7}};
    threads[3].initial=3; // Preserve suspension counts owned by somebody else.
    for(auto &entry:threads)entry.rip=g_game_base+0x1000;
    protections={};
    cursor=opens=suspends=contexts=acquires=restores=flushes=reads=snapshots=0;
    fail_open=fail_suspend=fail_context=fail_protection=0;
    fail_snapshot=fail_first=fail_next=fail_pin=fail_allocate=false;
    fail_trampoline_flush=fail_second_read=pinned=snapshot_open=mutation_after_suspend=committed=false;
    fail_initial_read=fail_second_snapshot=fail_second_first=fail_second_next=new_worker=false;
    reuse_terminated_id=false;
    mutation_rva=0; last_error=ERROR_SUCCESS;
    g_photo_update_trampoline=nullptr; g_original_photo_mode_update=nullptr;
    g_original_manual_camera_update=nullptr; g_get_camera_manager=nullptr;
    g_enable_manual_camera=nullptr; g_disable_manual_camera=nullptr;
}
void finished(bool installed)
{
    require(!snapshot_open,"snapshot leaked");
    for(const auto &entry:threads)
    {
        require(!entry.opened || entry.closed,"thread handle leaked");
        require(entry.suspends==entry.resumes,"own suspension not balanced");
    }
    for(const auto &region:protections)require(!region.active,"page protection not restored");
    if(!installed)
    {
        unchanged(); require(!committed && !allocation,"failed installation retained trampoline/publication");
        require(!g_original_photo_mode_update && !g_original_manual_camera_update && !g_photo_update_trampoline &&
            !g_get_camera_manager && !g_enable_manual_camera && !g_disable_manual_camera,"failed installation retained originals");
        return;
    }
    require(committed && pinned,"successful installation not published/pinned");
    originals_ready();
    require(acquires==5 && restores==5 && flushes==5,"successful preparation/cache flush inventory");
    require(std::memcmp(allocation,expected_photo_update_prologue.data(),expected_photo_update_prologue.size())==0,
        "trampoline did not preserve complete native prologue");
    const auto jump_target=[](const std::uint8_t *jump)
    {
        require(jump[0]==0xFF && jump[1]==0x25 && !jump[2] && !jump[3] && !jump[4] && !jump[5],"absolute jump encoding");
        std::uintptr_t target=0; std::memcpy(&target,jump+6,sizeof(target)); return target;
    };
    require(jump_target(static_cast<const std::uint8_t *>(allocation)+expected_photo_update_prologue.size())==
        g_game_base+photo_mode_update_rva+expected_photo_update_prologue.size(),"trampoline continuation");
    require(jump_target(image.data()+photo_mode_update_rva)==reinterpret_cast<std::uintptr_t>(&photo_mode_update_hook),"Photo detour target");
    for(std::size_t index=14;index<expected_photo_update_prologue.size();++index)
        require(image[photo_mode_update_rva+index]==0x90,"Photo detour padding");
    require(*reinterpret_cast<void **>(image.data()+manual_camera_vtable_slot_rva)==
        reinterpret_cast<void *>(&manual_camera_update_hook),"manual vtable publication");
    const std::array<std::uint8_t,5> roll{0x31,0xC0,0x90,0x90,0x90};
    require(std::memcmp(image.data()+0xC15611,roll.data(),roll.size())==0 &&
        std::memcmp(image.data()+0xC156B0,roll.data(),roll.size())==0,"exact two roll patches");
    require(image[native_focus_pause::patch_rva]==0,"focus displacement");
    std::int32_t first=0,second=0;
    std::memcpy(&first,image.data()+0x288FF9,4); std::memcpy(&second,image.data()+0x289040,4);
    require(first==0x03C39595 && second==0x03C3954E,"clock ownership displacements");
    // Bytes around every patch and all unmodified native guards stay exact.
    for(const auto &region:originals)
        for(std::size_t index=0;index<region.bytes.size();++index)
        {
            const auto rva=region.rva+index;
            bool changed=rva>=manual_camera_vtable_slot_rva && rva<manual_camera_vtable_slot_rva+sizeof(void *);
            for(std::size_t range=0;range<patch_rvas.size();++range)
                changed=changed || (rva>=patch_rvas[range] && rva-patch_rvas[range]<patch_sizes[range]);
            if(!changed)require(image[rva]==region.bytes[index],"unrelated native byte changed");
        }
}
void run(bool expected,bool hash=true,std::size_t size=native_focus_pause::image_size)
{ require(install_camera_hooks(size,hash)==expected,"installation result"); finished(expected); }
}

int main(int argc,char **argv)
{
    using namespace fixture;
    require(argc==2,"native signature file argument");
    g_game_base=reinterpret_cast<std::uintptr_t>(image.data());
    std::ifstream input(argv[1],std::ios::binary);
    std::uint32_t count=0; input.read(reinterpret_cast<char *>(&count),4);
    require(count==11,"native camera signature count");
    for(std::uint32_t index=0;index<count;++index)
    {
        std::uint32_t rva=0,size=0;
        input.read(reinterpret_cast<char *>(&rva),4); input.read(reinterpret_cast<char *>(&size),4);
        require(rva<image.size() && size<=image.size()-rva,"native signature bounds");
        input.read(reinterpret_cast<char *>(image.data()+rva),size);
        originals.push_back({rva-8,{}});
        originals.back().bytes.resize(size+16);
    }
    require(input.good() && input.peek()==std::char_traits<char>::eof(),"native signature file exact length");
    for(const auto &guard:native_focus_pause::guards)
    {
        std::memcpy(image.data()+guard.rva,guard.bytes.data(),guard.size);
        originals.push_back({guard.rva-8,std::vector<std::uint8_t>(guard.size+16)});
    }
    std::memcpy(image.data()+photo_mode_update_rva,expected_photo_update_prologue.data(),expected_photo_update_prologue.size());
    *reinterpret_cast<void **>(image.data()+manual_camera_vtable_slot_rva)=reinterpret_cast<void *>(g_game_base+manual_camera_update_rva);
    originals.push_back({photo_mode_update_rva-8,std::vector<std::uint8_t>(expected_photo_update_prologue.size()+16)});
    originals.push_back({manual_camera_vtable_slot_rva-8,std::vector<std::uint8_t>(sizeof(void *)+16)});
    for(auto &region:originals)std::memcpy(region.bytes.data(),image.data()+region.rva,region.bytes.size());

    reset("success"); run(true);
    reset("unverified game"); run(false,false);
    reset("wrong image size"); run(false,true,native_focus_pause::image_size-1);
    reset("pin failure"); fail_pin=true; run(false);
    reset("allocation failure"); fail_allocate=true; run(false);
    reset("trampoline flush failure"); fail_trampoline_flush=true; run(false);
    reset("snapshot failure"); fail_snapshot=true; run(false);
    reset("first enumeration failure"); fail_first=true; run(false);
    reset("empty snapshot"); threads.clear(); run(false);
    reset("truncated enumeration"); fail_next=true; run(false);
    reset("second snapshot failure"); fail_second_snapshot=true; run(false);
    reset("second first-entry failure"); fail_second_first=true; run(false);
    reset("second truncated enumeration"); fail_second_next=true; run(false);
    reset("worker created during enrollment"); new_worker=true; run(false);
    reset("thread capacity");
    for(DWORD id=100;id<612;++id)threads.push_back({id,7});
    run(false);
    for(int index=1;index<=2;++index)
    {
        reset("OpenThread failure "+std::to_string(index)); fail_open=index; run(false);
        reset("SuspendThread failure "+std::to_string(index)); fail_suspend=index; run(false);
        reset("GetThreadContext failure "+std::to_string(index)); fail_context=index; run(false);
    }
    reset("terminated worker before suspension"); threads[2].exit_code=0; run(true);
    reset("both enrolled workers terminated"); threads[2].exit_code=threads[3].exit_code=17; run(true);
    reset("terminated thread ID reused during enrollment"); threads[2].exit_code=0; reuse_terminated_id=true; run(false);
    reset("worker terminated after suspension"); threads[2].exit_during_context=true; run(true);
    reset("unreadable failed-suspend exit status"); threads[2].fail_exit_query=true; fail_suspend=1; run(false);
    reset("unreadable failed-context exit status"); threads[2].fail_exit_query=true; fail_context=1; run(false);
    reset("terminated status unreadable"); threads[2].exit_code=0; threads[2].fail_exit_query=true; run(false);
    for(int index=1;index<=5;++index)
    { reset("VirtualProtect failure "+std::to_string(index)); fail_protection=index; run(false); }
    reset("suspended revalidation read failure"); fail_second_read=true; run(false);
    reset("initial guard read failure"); fail_initial_read=true; run(false);
    for(auto rva:{photo_mode_update_rva,manual_camera_vtable_slot_rva,native_focus_pause::patch_rva})
    {
        reset("initial signature changed"); mutation_rva=rva; mutation_after_suspend=true;
        image[rva]^=1; run(false);
    }
    for(auto rva:{photo_mode_update_rva,native_focus_pause::patch_rva,std::uintptr_t{0x288FF9}})
    { reset("suspended signature changed"); mutation_rva=rva; run(false); }
    for(std::size_t index=0;index<patch_rvas.size();++index)
    {
        for(std::size_t byte=0;byte<patch_sizes[index];++byte)
        {
            reset("RIP inside range "+std::to_string(index)+" byte "+std::to_string(byte));
            threads[3].rip=g_game_base+patch_rvas[index]+byte; run(false);
        }
        reset("RIP immediately before modified instruction");
        threads[2].rip=g_game_base+patch_rvas[index]-1; run(true);
        reset("RIP immediately after modified instruction");
        threads[3].rip=g_game_base+patch_rvas[index]+patch_sizes[index]; run(true);
    }
    reset("foreign process/current thread are not suspended");
    threads[0].rip=threads[1].rip=g_game_base+photo_mode_update_rva+4; run(true);
    reset("RAII resumes on early return");
    { ThreadSuspension suspension; require(suspension.suspend_other_threads(),"standalone suspension"); }
    finished(false);
    reset("final cleanup");
    std::cout<<"Actual camera startup transaction: "<<checks<<" checks passed\n";
}
