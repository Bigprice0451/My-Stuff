#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

// Callers validate the exact native GetProcess/SetProcess prologues and host
// before constructing Methods. This helper changes only the current thread's
// native process context; it owns no hook, scheduler, process or animation.
namespace native_process_context
{
struct Methods
{
    bool (*read)(std::uintptr_t,void *,std::size_t)=nullptr;
    bool (*write)(std::uintptr_t,const void *,std::size_t)=nullptr;
    LPVOID (WINAPI *tls_value)(DWORD)=&TlsGetValue;
    void *(*get)()=nullptr;
    void (*set)(void *)=nullptr;
};
struct Result
{
    bool entered=false,executed=false,restored=true;
    explicit operator bool()const{return entered&&executed&&restored;}
};
inline constexpr std::uintptr_t tls_index_rva=0x2FFAFD4;

template<class Function>
Result invoke(std::uintptr_t base,const Methods &methods,void *process,Function &&function)
{
    Result result{};
    if(!base||base>std::numeric_limits<std::uintptr_t>::max()-tls_index_rva||
       !process||!methods.read||!methods.write||!methods.tls_value||!methods.get||!methods.set)return result;
    DWORD index=TLS_OUT_OF_INDEXES;
    if(!methods.read(base+tls_index_rva,&index,sizeof(index))||index==TLS_OUT_OF_INDEXES)return result;
    const auto thread=GetCurrentThreadId();
    const auto tls=reinterpret_cast<std::uintptr_t>(methods.tls_value(index));
    std::array<std::uintptr_t,2> saved{},confirmed{};
    if(tls<0x10000||tls>std::numeric_limits<std::uintptr_t>::max()-0xA0||
       !methods.read(tls+0x90,saved.data(),sizeof(saved)))return result;
    const auto previous=methods.get();
    result.restored=false;
    methods.set(process);
    result.entered=methods.get()==process;
    if(result.entered){function();result.executed=true;}
    // GetProcess substitutes a default for a null kind or pointer. Calling
    // SetProcess(previous) would overwrite a caller's foreign/null kind with
    // the Process tag, even when the effective pointer appears unchanged.
    // Restore the actual saved pair only to this same owning-thread TLS block.
    if(GetCurrentThreadId()!=thread||
       reinterpret_cast<std::uintptr_t>(methods.tls_value(index))!=tls)return result;
    result.restored=methods.write(tls+0x90,saved.data(),sizeof(saved))&&
        methods.read(tls+0x90,confirmed.data(),sizeof(confirmed))&&confirmed==saved&&methods.get()==previous;
    return result;
}
}
