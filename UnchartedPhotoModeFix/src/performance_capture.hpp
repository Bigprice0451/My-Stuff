#pragma once
#include <Windows.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <cwchar>

// Versioned, read-only recorder interface. Probes are dormant unless requested.
// No allocation, file I/O, engine calls or blocking waits in a probe. The fixed
// event ring reports losses explicitly; cumulative counters remain approximate.
namespace performance_capture
{
enum class Site : unsigned
{
    photo_before, photo_native, photo_after, body_sync, body_consumer,
    body_native, cloth_process, cloth_kick, cloth_output, gpu_submission,
    gpu_native, camera_target, camera_eye, reshade_present,
    body_gate, body_owner, body_base, pose_history, pose_overlay,
    camera_start, camera_settings, camera_focus, camera_damp, camera_sway,
    camera_zoom_settings, camera_interaction_pose, count
};
inline constexpr std::array<const char *,static_cast<unsigned>(Site::count)> names{
    "photo_before","photo_native","photo_after","body_sync","body_consumer",
    "body_native","cloth_process","cloth_kick","cloth_output","gpu_submission",
    "gpu_native","camera_target","camera_eye","reshade_present",
    "body_gate","body_owner","body_base","pose_history","pose_overlay",
    "camera_start","camera_settings","camera_focus","camera_damp","camera_sway",
    "camera_zoom_settings","camera_interaction_pose"};

// camera_query publishes native controller identity/settings even for a fast
// focus/final-pose call, so recordings retain camera worker handoffs.
enum class EventKind : std::uint64_t { slow_scope=1, camera_start=2, activity=3, session=4, camera_query=5 };
inline constexpr std::size_t event_capacity=8192;
struct alignas(64) Event
{
    std::atomic<std::uint64_t> sequence{0},begin{0},end{0},thread{0},site{0},kind{0},arg0{0},arg1{0};
};
struct alignas(64) Counter
{
    std::atomic<std::uint64_t> calls{0},total_ticks{0},maximum_ticks{0},slow_calls{0};
    std::array<std::uint64_t,4> reserved{};
};
struct alignas(64) State
{
    std::uint64_t magic=0x3152455054535055; // UPSTPER1
    std::uint32_t version=4,count=names.size();
    std::uint64_t frequency=0;
    std::atomic<std::uint64_t> deadline_ms{0};
    std::uint32_t capacity=event_capacity,event_size=sizeof(Event);
    std::atomic<std::uint64_t> event_next{0},event_dropped{0},session{0};
    std::array<Counter,names.size()> counters{};
    std::array<Event,event_capacity> events{};
};
static_assert(sizeof(Counter)==64&&sizeof(Event)==64&&offsetof(State,counters)==64);
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
// Data export avoids stale linker maps after ordinary builds. The recorder
// validates the PE export and this schema; it never calls into the game.
extern "C" { __declspec(dllexport) inline State ChloePerformanceTelemetry; }
inline State &state=ChloePerformanceTelemetry;
inline std::array<std::atomic_flag,event_capacity> event_writers{};
inline std::atomic<std::uint64_t> observed_activity{0};
inline HANDLE request_event=nullptr,stop_event=nullptr;
inline bool active() noexcept { return state.deadline_ms.load(std::memory_order_relaxed)!=0; }
inline std::uint64_t qpc() noexcept
{ LARGE_INTEGER value{};return QueryPerformanceCounter(&value)?static_cast<std::uint64_t>(value.QuadPart):0; }
inline void event(EventKind kind,Site site,std::uint64_t begin,std::uint64_t end,
                  std::uint64_t arg0=0,std::uint64_t arg1=0) noexcept
{
    const auto sequence=state.event_next.fetch_add(1,std::memory_order_relaxed);
    const auto index=sequence%event_capacity;
    if(event_writers[index].test_and_set(std::memory_order_acquire))
    {state.event_dropped.fetch_add(1,std::memory_order_relaxed);return;}
    auto &slot=state.events[index];
    slot.sequence.store(0,std::memory_order_release);
    slot.begin.store(begin);slot.end.store(end);slot.thread.store(GetCurrentThreadId());
    slot.site.store(static_cast<unsigned>(site));slot.kind.store(static_cast<unsigned>(kind));
    slot.arg0.store(arg0);slot.arg1.store(arg1);
    slot.sequence.store(sequence+1,std::memory_order_release);
    event_writers[index].clear(std::memory_order_release);
}
inline void observe_activity(std::uint64_t mask) noexcept
{ if(active())observed_activity.fetch_or(mask,std::memory_order_relaxed); }
inline void arm()
{
    // One startup arm; never reset shared counters while callbacks are running.
    if(state.frequency)return;
    LARGE_INTEGER frequency{};
    if(!QueryPerformanceFrequency(&frequency)||frequency.QuadPart<=0)return;
    state.frequency=static_cast<std::uint64_t>(frequency.QuadPart);
    wchar_t name[80]{};
    std::swprintf(name,80,L"Local\\ChloePerformanceCapture-%lu",GetCurrentProcessId());
    request_event=CreateEventW(nullptr,FALSE,FALSE,name);
    std::swprintf(name,80,L"Local\\ChloePerformanceStop-%lu",GetCurrentProcessId());
    stop_event=CreateEventW(nullptr,FALSE,FALSE,name);
}
inline void poll_request()
{
    // Rendering thread only. Idle probes do one atomic load; the event is
    // checked at 10 Hz, never in a cloth/animation worker or native engine call.
    static ULONGLONG next_poll=0;
    static std::uint64_t previous_activity=~std::uint64_t{0};
    const auto now=GetTickCount64();
    if(active())
    {
        const auto activity=observed_activity.exchange(0,std::memory_order_relaxed);
        if(activity!=previous_activity)
        {const auto stamp=qpc();event(EventKind::activity,Site::camera_start,stamp,stamp,activity,previous_activity);previous_activity=activity;}
    }
    if(now<next_poll||!request_event)return;
    next_poll=now+100;
    if(stop_event&&WaitForSingleObject(stop_event,0)==WAIT_OBJECT_0)
        state.deadline_ms.store(0,std::memory_order_release);
    else if(WaitForSingleObject(request_event,0)==WAIT_OBJECT_0)
    {
        state.deadline_ms.store(now+75000,std::memory_order_release);
        previous_activity=~std::uint64_t{0};observed_activity.store(0);
        const auto session=state.session.fetch_add(1)+1,stamp=qpc();
        event(EventKind::session,Site::camera_start,stamp,stamp,session);
    }
    else if(const auto deadline=state.deadline_ms.load(std::memory_order_relaxed); deadline&&now>=deadline)
        // Return every animation worker to the one-load idle path after a
        // recording. Leaving an expired nonzero deadline queried the clock
        // for every probe for the rest of the process lifetime.
        state.deadline_ms.store(0,std::memory_order_release);
}
inline void shutdown()
{
    if(request_event){CloseHandle(request_event);request_event=nullptr;}
    if(stop_event){CloseHandle(stop_event);stop_event=nullptr;}
    state.deadline_ms.store(0,std::memory_order_release);
}
class Scope
{
public:
    explicit Scope(Site site) noexcept
    {
        site_=site;
        const auto deadline=state.deadline_ms.load(std::memory_order_acquire);
        if(!deadline||GetTickCount64()>=deadline)return;
        LARGE_INTEGER now{};
        if(!QueryPerformanceCounter(&now))return;
        counter_=&state.counters[static_cast<unsigned>(site)];started_=now.QuadPart;
    }
    Scope(const Scope &)=delete;
    Scope &operator=(const Scope &)=delete;
    void tag(EventKind kind,std::uint64_t arg0,std::uint64_t arg1) noexcept
    {kind_=kind;arg0_=arg0;arg1_=arg1;}
    bool recording() const noexcept {return counter_!=nullptr;}
    ~Scope()
    {
        if(!counter_)return;
        LARGE_INTEGER now{};
        if(!QueryPerformanceCounter(&now)||now.QuadPart<started_)return;
        const auto ticks=static_cast<std::uint64_t>(now.QuadPart-started_);
        counter_->calls.fetch_add(1,std::memory_order_relaxed);
        counter_->total_ticks.fetch_add(ticks,std::memory_order_relaxed);
        auto old=counter_->maximum_ticks.load(std::memory_order_relaxed);
        while(old<ticks&&!counter_->maximum_ticks.compare_exchange_weak(old,ticks,std::memory_order_relaxed)){}
        if(ticks>=state.frequency/1000)counter_->slow_calls.fetch_add(1,std::memory_order_relaxed);
        if(kind_!=EventKind::slow_scope||ticks>=state.frequency/2000)
            event(kind_,site_,started_,now.QuadPart,arg0_,arg1_);
    }
private:
    Counter *counter_=nullptr;std::int64_t started_=0;
    Site site_=Site::photo_before;EventKind kind_=EventKind::slow_scope;
    std::uint64_t arg0_=0,arg1_=0;
};

template<class Function> decltype(auto) measure(Site site,Function &&function)
{
    Scope scope(site);
    return std::forward<Function>(function)();
}
}
