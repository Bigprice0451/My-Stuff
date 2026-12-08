#pragma once
#include "body_pose_runtime.hpp"
#include "pose_editor_store.hpp"
#include <string>

namespace pose_library_bridge
{
struct State {bool installed=false,frozen=false,dragging=false;std::uint32_t epoch=0;int selected=-1;std::uint64_t revision=0;};
enum class Receipt {waiting,applied,rejected,interrupted};
struct Backend
{
    body_pose::Runtime &body;
    State state()
    {
        const auto status=body.snapshot();const auto editor=body.editor_status();
        // An idle editor advances its internal release revision each Photo
        // update. It has no pose edits to protect until a pose is available.
        return {status.installed,status.frozen,editor.dragging,status.epoch,status.selected,editor.available?editor.revision:0};
    }
    bool queue(const pose_editor::Record &pose,const State &expected,std::uint64_t deadline,std::uint64_t &serial)
    {
        const pose_editor::CommandToken token{{expected.epoch,expected.selected},expected.revision};
        return body.request_user_pose(native_body::pose_index,pose,expected.epoch,deadline,&serial,&token);
    }
    void cancel(std::uint64_t serial){body.cancel_user_pose(serial);}
    Receipt receipt(std::uint64_t serial,const State &before)
    {
        const auto current=state();const auto receipt=body.user_pose_receipt();
        if(!current.frozen||current.epoch!=before.epoch||receipt.serial!=serial)return Receipt::interrupted;
        using Status=body_pose::Runtime::UserPoseState;
        if(receipt.state==Status::rejected||receipt.state==Status::none)return Receipt::rejected;
        if(receipt.state==Status::queued)return Receipt::waiting;
        if(current.selected!=native_body::pose_index||current.revision!=receipt.revision)return Receipt::interrupted;
        // The complete native body and finger interpreters must both finish.
        return (receipt.segments&5)==5?Receipt::applied:Receipt::waiting;
    }
};

// A local message pipe, pumped by ReShade's existing render callback. NOWAIT
// operations are bounded and never block rendering or create a game thread.
// The receiver only publishes intent; Runtime::synchronize and its complete
// native interpreters own application and acknowledgment.
template<class Target>class Server
{
public:
    explicit Server(Target target,const wchar_t *prefix=L"UnchartedPhotoStudio.PoseBridge.v1."):target_(target),prefix_(prefix){}
    ~Server(){close();}
    Server(const Server &)=delete;Server &operator=(const Server &)=delete;
    void close()
    {
        if(serial_)target_.cancel(serial_);
        if(pipe_!=INVALID_HANDLE_VALUE){DisconnectNamedPipe(pipe_);CloseHandle(pipe_);pipe_=INVALID_HANDLE_VALUE;}
        connected_=responded_=false;serial_=0;
    }
    void tick()
    {
        const auto now=GetTickCount64();if(now<next_poll_)return;next_poll_=now+50;
        if(pipe_==INVALID_HANDLE_VALUE)
        {
            if(!target_.state().installed)return;
            const auto name=std::wstring(L"\\\\.\\pipe\\")+prefix_+std::to_wstring(GetCurrentProcessId());
            pipe_=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_FIRST_PIPE_INSTANCE,
                PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_NOWAIT|PIPE_REJECT_REMOTE_CLIENTS,1,4096,65536,0,nullptr);
            if(pipe_==INVALID_HANDLE_VALUE){next_poll_=now+5000;return;}
        }
        if(!connected_)
        {
            const bool connected=ConnectNamedPipe(pipe_,nullptr)!=FALSE;
            const auto error=connected?ERROR_SUCCESS:GetLastError();
            if(!connected&&error!=ERROR_PIPE_CONNECTED){if(error!=ERROR_PIPE_LISTENING)close();return;}
            connected_=true;deadline_=now+3000;
        }
        DWORD bytes=0;
        if(!PeekNamedPipe(pipe_,nullptr,0,nullptr,&bytes,nullptr)){close();return;}
        if(responded_){if(now>=deadline_)close();return;}
        if(serial_)
        {
            switch(target_.receipt(serial_,expected_))
            {
            case Receipt::applied:reply(true,"applied","Chloe is using the pose. Save it in Photo Studio if you want to keep it.");return;
            case Receipt::rejected:reply(false,"unsupported_pose","The game rejected this pose; no application was confirmed.");return;
            case Receipt::interrupted:reply(false,"stale_actor","The frozen pose or character changed. Send the pose again when ready.");return;
            default:break;
            }
            if(now>=deadline_){target_.cancel(serial_);reply(false,"timeout","The game did not confirm the pose. Check Chloe before retrying.");}
            return;
        }
        if(!bytes){if(now>=deadline_)close();return;}
        if(bytes>65536){reply(false,"invalid_request","The pose request is too large.");return;}
        std::string request(bytes,'\0');DWORD read=0;
        if(!ReadFile(pipe_,request.data(),bytes,&read,nullptr)||read!=bytes)
        {reply(false,"invalid_request","The pose request was incomplete.");return;}
        process(request,now);
    }
private:
    void reply(bool ok,const char *code,const char *message,bool status=false)
    {
        std::string result="{\"schema\":1,\"ok\":";result+=ok?"true":"false";
        result+=",\"code\":\"";result+=code;result+="\",\"message\":\"";result+=message;result+='"';
        if(status)
        {
            result+=",\"ready\":";result+=ok?"true":"false";
            result+=",\"epoch\":"+std::to_string(expected_.epoch)+",\"selected\":"+std::to_string(expected_.selected)+
                ",\"revision\":"+std::to_string(expected_.revision)+",\"capabilities\":[\"static_full_body_genesis9_female\"]";
        }
        result+='}';DWORD written=0;
        if(!WriteFile(pipe_,result.data(),static_cast<DWORD>(result.size()),&written,nullptr)||written!=result.size()){close();return;}
        // Keep the connection open until the client consumes/closes it. An
        // immediate DisconnectNamedPipe could discard unread acknowledgment.
        responded_=true;deadline_=GetTickCount64()+5000;
    }
    void process(std::string_view request,std::uint64_t now)
    {
        std::string_view row;namespace file=camera_bookmarks::detail;
        if(!file::next_line(request,row)){reply(false,"invalid_request","Missing request header.");return;}
        file::Line header{row};unsigned version=0;
        if(header.token()!="CHLOE_POSE_BRIDGE"||!file::number(header,version)||version!=1)
        {reply(false,"invalid_request","Unsupported connection version.");return;}
        const auto action=header.token();expected_=target_.state();
        if(action=="STATUS"&&header.end()&&request.empty())
        {
            const bool ready=expected_.installed&&expected_.frozen&&!expected_.dragging;
            reply(ready,ready?"ready":"not_frozen",ready?"Chloe is ready for a pose.":"Freeze Chloe in Photo Mode and finish any current drag first.",true);return;
        }
        State supplied;supplied.installed=supplied.frozen=true;
        if(action!="APPLY"||!file::number(header,supplied.epoch)||!file::number(header,supplied.selected)||
           !file::number(header,supplied.revision)||!header.end())
        {reply(false,"invalid_request","Malformed pose request.");return;}
        if(!expected_.frozen){reply(false,"not_frozen","Freeze Chloe in Photo Mode first.");return;}
        if(expected_.epoch!=supplied.epoch||expected_.selected!=supplied.selected||expected_.revision!=supplied.revision)
        {reply(false,"stale_actor","The frozen pose changed while preparing the request. Send it again.");return;}
        std::vector<pose_editor::StoredPose> records;std::uint64_t next=0;
        if(!pose_editor::storage_detail::decode(request,records,next)||records.size()!=1||
           records[0].record.source.id!=native_body::source_id||!records[0].record.custom)
        {reply(false,"unsupported_pose","The imported body pose did not validate.");return;}
        if(!target_.queue(records[0].record,supplied,now+3000,serial_))
        {reply(false,"busy","Chloe is busy with another pose change. Finish it and try again.");return;}
        deadline_=now+5000;
    }
    Target target_;std::wstring prefix_;HANDLE pipe_=INVALID_HANDLE_VALUE;
    State expected_{};std::uint64_t next_poll_=0,deadline_=0,serial_=0;
    bool connected_=false,responded_=false;
};
}
