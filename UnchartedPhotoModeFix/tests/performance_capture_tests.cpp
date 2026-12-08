#define PHOTO_STUDIO_PERFORMANCE_CAPTURE
#include "../src/performance_capture.hpp"
#include <cstdlib>
#include <iostream>

static void require(bool ok,const char *why)
{if(!ok){std::cerr<<why<<'\n';std::exit(1);}}

int main()
{
    using namespace performance_capture;
    arm();
    require(request_event&&state.frequency,"recorder initialization");
    state.deadline_ms.store(GetTickCount64()-1);
    poll_request();
    require(state.deadline_ms.load()==0,"expired recording kept probes awake");
    {Scope scope(Site::body_consumer);}
    require(state.counters[static_cast<unsigned>(Site::body_consumer)].calls.load()==0,"idle recording collected timings");
    SetEvent(request_event);Sleep(110);poll_request();
    require(state.deadline_ms.load()>GetTickCount64()+60000,"new recording did not restart");
    {Scope scope(Site::body_consumer);}
    require(state.counters[static_cast<unsigned>(Site::body_consumer)].calls.load()==1,"active recording lost timings");
    const auto before=state.event_next.load();
    {Scope scope(Site::camera_start);scope.tag(EventKind::camera_start,123,0x2985388);}
    require(state.event_next.load()==before+1,"camera event lost");
    const auto &record=state.events[before%event_capacity];
    require(record.sequence.load()==before+1&&record.kind.load()==2&&record.arg0.load()==123,"event publication/schema");
    require(record.end.load()>=record.begin.load()&&record.thread.load()==GetCurrentThreadId(),"event timing/thread identity");
    const auto query_before=state.event_next.load();
    {Scope scope(Site::camera_focus);scope.tag(EventKind::camera_query,0x12340000,0xD974D484);}
    const auto &query=state.events[query_before%event_capacity];
    require(state.event_next.load()==query_before+1&&query.kind.load()==5&&
        query.arg0.load()==0x12340000&&query.arg1.load()==0xD974D484&&query.thread.load()==GetCurrentThreadId(),
        "fast camera query lost its controller/settings/worker identity");
    {Scope scope(Site::body_native);Sleep(2);}
    require(state.event_next.load()>before+1,"slow scope missing");
    SetEvent(stop_event);Sleep(110);poll_request();
    require(!active(),"stop request did not disarm probes");
    shutdown();
    std::cout<<"Recorder expiry, idle and restart checks passed\n";
}
