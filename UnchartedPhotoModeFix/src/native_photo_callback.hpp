#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <limits>
#include <mutex>

// PhotoUpdate is a scheduled native job, not a permanently assigned OS thread.
// Only the guarded host Photo/exit callbacks create this scope. UI handlers may
// queue intent but must never create one. Keep it around our short pre/post
// callback work, never around original PhotoUpdate/exit or a scheduler wait.
namespace native_photo_callback
{
enum class Kind { update, exit };
class Scope;
namespace detail
{
inline std::recursive_mutex gate;
inline std::recursive_mutex native_gate;
inline thread_local const Scope *current=nullptr;
inline thread_local unsigned exit_depth=0;
inline std::atomic<unsigned> exits{0};
inline std::atomic<std::uint64_t> generation{1};
inline bool entry_allowed(Kind kind)
{
    const auto count=exits.load(std::memory_order_acquire);
    return count==0||(count==1&&exit_depth&&kind==Kind::exit);
}
}
class Scope
{
public:
    explicit Scope(Kind kind):lock_(detail::gate,std::defer_lock),kind_(kind)
    {
        if((kind!=Kind::update&&kind!=Kind::exit)||!detail::entry_allowed(kind)||!lock_.try_lock())return;
        generation_=detail::generation.load(std::memory_order_acquire);
        thread_=GetCurrentThreadId();previous_=detail::current;detail::current=this;
    }
    ~Scope(){if(thread_)detail::current=previous_;}
    Scope(const Scope &)=delete;
    Scope &operator=(const Scope &)=delete;
    explicit operator bool()const
    {
        return thread_&&thread_==GetCurrentThreadId()&&detail::entry_allowed(kind_)&&
            generation_!=std::numeric_limits<std::uint64_t>::max()&&
            generation_==detail::generation.load(std::memory_order_acquire);
    }
    Kind kind()const{return kind_;}
private:
    std::unique_lock<std::recursive_mutex> lock_;
    const Scope *previous_=nullptr;
    DWORD thread_=0;
    std::uint64_t generation_=0;
    Kind kind_;
};
// Thread-local authorization prevents a UI/foreign worker from borrowing an
// active callback. Nonblocking shared serialization lets a forced native exit
// continue on contention rather than wait behind work it may be tearing down.
inline bool authorized(){return detail::current&&static_cast<bool>(*detail::current);}

// Only synchronous native leaf/wrapper work belongs here, including its final
// pointer validation. Never hold this gate around body/cohort/capture barriers.
// A forced exit may revoke a callback while it is waiting at such a barrier.
class Action
{
public:
    Action():lock_(detail::native_gate,std::defer_lock)
    {
        if(!authorized()||!lock_.try_lock())return;
        accepted_=authorized();
        if(!accepted_)lock_.unlock();
    }
    explicit operator bool()const{return accepted_;}
private:
    std::unique_lock<std::recursive_mutex> lock_;
    bool accepted_=false;
};

// The guarded common native exit owns this for prepare/release/original/after.
// Revoke old callbacks BEFORE draining actions. Drop the native mutex before
// original teardown can wait for jobs; those jobs reject new Action entry.
// Only this explicit exit context may perform scoped cleanup while fenced.
class ExitFence
{
public:
    ExitFence()
    {
        detail::exits.fetch_add(1,std::memory_order_acq_rel);
        auto previous=detail::generation.load(std::memory_order_relaxed);
        while(previous!=std::numeric_limits<std::uint64_t>::max()&&
              !detail::generation.compare_exchange_weak(previous,previous+1,std::memory_order_acq_rel)){}
        {std::lock_guard drain(detail::native_gate);}
        ++detail::exit_depth;
    }
    ~ExitFence(){--detail::exit_depth;detail::exits.fetch_sub(1,std::memory_order_release);}
    ExitFence(const ExitFence &)=delete;
    ExitFence &operator=(const ExitFence &)=delete;
};
}
