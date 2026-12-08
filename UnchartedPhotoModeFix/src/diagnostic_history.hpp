#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <atomic>
#include <array>
#include <cstdio>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>

namespace diagnostic_history
{
inline std::string quote(std::string_view value)
{
    constexpr char hex[]="0123456789abcdef";
    std::string result="\"";
    for(unsigned char c:value)
    {
        if(c=='"'||c=='\\'){result+='\\';result+=static_cast<char>(c);}
        else if(c<32){result+="\\u00";result+=hex[c>>4];result+=hex[c&15];}
        else result+=static_cast<char>(c);
    }
    result+='"';return result;
}
inline std::string utc_time()
{
    SYSTEMTIME t{};GetSystemTime(&t);char text[32]{};
    std::snprintf(text,sizeof(text),"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
        t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    return text;
}

// Animation callbacks only enqueue copied text. Only the ReShade present/destroy
// thread opens or writes files. No engine pointer, callback or lock crosses into
// the file writer. WriteFile avoids a userspace buffer lost on a game crash.
// A bounded queue fails visibly in ReShade.log and records an explicit gap; it
// never stalls animation waiting for disk or silently overwrites older events.
class Recorder
{
public:
    static constexpr std::size_t queue_limit=512, event_limit=128*1024;
    using Report=void (*)(const char *);
    Recorder()=default;
    Recorder(const Recorder &)=delete;
    ~Recorder(){if(file_!=INVALID_HANDLE_VALUE)CloseHandle(file_);}
    void configure(std::filesystem::path directory,Report report)
    {directory_=std::move(directory);report_=report;enabled_.store(true);}
    bool enabled()const noexcept{return enabled_.load(std::memory_order_relaxed);}
    void failure()noexcept{lost_.fetch_add(1,std::memory_order_relaxed);}
    void enqueue(std::string_view type,std::string fields)noexcept
    {
        if(!enabled())return;
        try
        {
            std::lock_guard lock(gate_);
            const auto sequence=++sequence_;
            if(queue_.size()>=queue_limit||fields.size()>event_limit){failure();return;}
            queue_.push_back("{\"schema\":1,\"sequence\":"+std::to_string(sequence)+
                ",\"utc\":"+quote(utc_time())+",\"uptime_ms\":"+std::to_string(GetTickCount64())+
                ",\"event\":"+quote(type)+(fields.empty()?"":","+fields)+"}\n");
            pending_.store(true,std::memory_order_release);
        }
        catch(...){failure();}
    }
    // Render-thread only, including initialization and runtime recreation.
    void drain()noexcept
    {
        if(!enabled())return;
        // Most frames have no events. Do not construct a temporary deque or
        // contend with an animation producer merely to discover an empty queue.
        // Opening/recovery and lost-event reporting retain their original path.
        if(file_!=INVALID_HANDLE_VALUE&&!pending_.load(std::memory_order_acquire)&&
           !lost_.load(std::memory_order_relaxed))return;
        try
        {
            if(file_==INVALID_HANDLE_VALUE&&!open())return;
            // Leave events queued if opening failed. Once a write fails, stop
            // this session file: a partial final line must never merge with a
            // later JSON object. A fresh file records the gap on the next retry.
            std::deque<std::string> events;
            {
                std::lock_guard lock(gate_);
                events.swap(queue_);
                // Producers publish under this same gate, so clearing the flag
                // cannot erase the notification for an event queued afterward.
                pending_.store(false,std::memory_order_release);
            }
            const auto lost=lost_.exchange(0);
            if(lost)
            {
                warn("Photo Studio history: events were lost; see history_gap in the diagnostic history.");
                enqueue("history_gap","\"lost_events\":"+std::to_string(lost));
            }
            for(std::size_t i=0;i<events.size();++i)
            {
                DWORD written=0;
                if(!WriteFile(file_,events[i].data(),static_cast<DWORD>(events[i].size()),&written,nullptr)||written!=events[i].size())
                {
                    lost_.fetch_add(events.size()-i);CloseHandle(file_);file_=INVALID_HANDLE_VALUE;
                    retry_after_=GetTickCount64()+5000;
                    warn("Photo Studio history: write failed; animation is unaffected. A new history file will be attempted.");break;
                }
            }
        }
        catch(...){failure();warn("Photo Studio history: diagnostic writer failed; animation is unaffected.");}
    }
    const std::filesystem::path &path()const{return path_;}
private:
    bool open()
    {
        if(GetTickCount64()<retry_after_)return false;
        retry_after_=GetTickCount64()+5000;
        std::error_code error;std::filesystem::create_directories(directory_,error);
        if(error){warn("Photo Studio history: cannot create the diagnostic directory; will retry.");return false;}
        auto stamp=utc_time();for(auto &c:stamp)if(c==':')c='-';
        for(unsigned suffix=0;suffix<1000;++suffix)
        {
            path_=directory_/std::filesystem::path("session-"+stamp+"-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(suffix)+".jsonl");
            file_=CreateFileW(path_.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file_!=INVALID_HANDLE_VALUE)
            {
                enqueue("session_started","\"process_id\":"+std::to_string(GetCurrentProcessId())+
                    ",\"build\":"+quote(__DATE__ " " __TIME__)+",\"timezone\":\"UTC\"");return true;
            }
            if(GetLastError()!=ERROR_FILE_EXISTS)break;
        }
        warn("Photo Studio history: cannot open a new diagnostic file; will retry.");return false;
    }
    void warn(const char *message)const noexcept{if(report_)report_(message);}
    std::atomic<bool> enabled_{false},pending_{false};std::atomic<std::uint64_t> lost_{0};
    std::mutex gate_;std::deque<std::string> queue_;std::uint64_t sequence_=0,retry_after_=0;
    std::filesystem::path directory_,path_;HANDLE file_=INVALID_HANDLE_VALUE;Report report_=nullptr;
};
inline Recorder recorder;
template<class Build>void record(std::string_view type,Build &&build)noexcept
{
    if(!recorder.enabled())return;
    try{recorder.enqueue(type,build());}catch(...){recorder.failure();}
}
}
