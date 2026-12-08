#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>
#include <cstdint>
#include <cwchar>

namespace native_face
{
namespace export_detail
{
// Windows argv quoting only. This command is passed directly to CreateProcess,
// with -File; none of its arguments is evaluated as PowerShell source text.
inline std::wstring quote(const std::wstring &value)
{
    std::wstring result=L"\"";
    std::size_t slashes=0;
    for(wchar_t c:value)
    {
        if(c==L'\\'){++slashes;continue;}
        result.append(slashes*(c==L'\"' ? 2 : 1),L'\\');slashes=0;
        if(c==L'\"')result+=L'\\';
        result+=c;
    }
    result.append(slashes*2,L'\\');result+=L'\"';return result;
}
inline std::wstring command(const std::vector<std::wstring> &arguments)
{
    std::wstring result;
    for(const auto &arg:arguments){if(!result.empty())result+=L' ';result+=quote(arg);}
    return result;
}
inline bool regular(const std::filesystem::path &path)
{std::error_code error;return path.is_absolute() && std::filesystem::is_regular_file(path,error) && !error;}
inline std::filesystem::path setting(const std::filesystem::path &ini,const wchar_t *key)
{
    wchar_t value[4096]{};
    const auto count=GetPrivateProfileStringW(L"DazExport",key,L"",value,std::size(value),ini.c_str());
    if(!count || count>=std::size(value)-1)return {};
    return std::filesystem::path(value);
}
}

// ReShade-thread controller for an explicit export. Only process-state polling
// runs in the game; geometry conversion and the two isolated DAZ loads belong
// to the external worker. Closing the game does not terminate a user's export.
class ExportJob
{
public:
    enum class State {idle,running,complete,failed};
    ExportJob()=default;
    ExportJob(const ExportJob &)=delete;
    ExportJob &operator=(const ExportJob &)=delete;
    ~ExportJob(){if(process_)CloseHandle(process_);}
    State state() const{return state_;}
    bool busy() const{return state_==State::running;}
    const std::string &message() const{return message_;}
    const std::filesystem::path &output() const{return output_;}
    const std::filesystem::path &details() const{return details_;}
    bool has_details() const{return has_details_;}

    bool start(const std::filesystem::path &configuration,const std::filesystem::path &store,std::uint64_t id,
               const std::string &expected_record_sha256={},bool body_pose=false)
    {
        poll();if(busy())return false;
        output_.clear();details_.clear();has_details_=false;body_pose_=body_pose;
        try
        {
            if(!expected_record_sha256.empty()&&(expected_record_sha256.size()!=64||
                expected_record_sha256.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos))
                return fail("The selected expression fingerprint is invalid. Reload it and try again.");
            if(!id || !export_detail::regular(store))return fail("Save a game pose or expression before exporting it.");
            const auto script=export_detail::setting(configuration,body_pose_?L"PoseWorkerScript":L"WorkerScript");
            const auto python=export_detail::setting(configuration,L"PythonExecutable");
            const auto daz=export_detail::setting(configuration,L"DazExecutable");
            const auto root=export_detail::setting(configuration,body_pose_?L"PoseOutputRoot":L"OutputRoot");
            if(!export_detail::regular(script) || !export_detail::regular(python) || !export_detail::regular(daz) || !root.is_absolute())
                return fail("External preset export is not configured.");
            wchar_t system[32768]{};
            const auto count=GetSystemDirectoryW(system,std::size(system));
            if(!count || count>=std::size(system))return fail("The Windows export launcher is unavailable.");
            const auto powershell=std::filesystem::path(system)/L"WindowsPowerShell"/L"v1.0"/L"powershell.exe";
            if(!export_detail::regular(powershell))return fail("The Windows export launcher is unavailable.");
            FILETIME now{};GetSystemTimeAsFileTime(&now);
            wchar_t identifier[17]{};
            std::swprintf(identifier,std::size(identifier),L"%08lX%08lX",now.dwHighDateTime,now.dwLowDateTime);
            output_=root/identifier;
            // DAZ's generated asset paths still pass through legacy path APIs.
            // Match the worker's bound before creating anything on disk.
            if(output_.native().size()>70)return fail("Preset export needs a shorter OutputRoot path (at most 53 characters).");
            std::error_code error;
            std::filesystem::create_directories(root,error);
            if(error)return fail("The preset export folder could not be created.");
            const auto jobs=root/L"Jobs";
            std::filesystem::create_directories(jobs,error);
            if(error)return fail("The preset export details folder could not be created.");
            details_=jobs/(std::wstring(identifier)+L".json");
            if(std::filesystem::exists(output_) || std::filesystem::exists(details_))
                return fail("An export already uses that name. Try exporting again.");
            std::vector<std::wstring> arguments{powershell.native(),L"-NoLogo",L"-NoProfile",L"-NonInteractive",
                L"-ExecutionPolicy",L"Bypass",L"-File",script.native(),L"-Store",store.native(),L"-Id",std::to_wstring(id),
                L"-Output",output_.native(),L"-StatusFile",details_.native(),L"-Python",python.native(),L"-DazExecutable",daz.native()};
            if(!expected_record_sha256.empty())
            {arguments.push_back(L"-ExpectedRecordSha256");arguments.emplace_back(expected_record_sha256.begin(),expected_record_sha256.end());}
            auto command=export_detail::command(arguments);
            if(command.size()>=32767)return fail("The configured export command is too long.");
            STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
            PROCESS_INFORMATION process{};
            // Reserve the UI message before the child is started: an allocation
            // failure must not leave a running child reported as a failed start.
            message_="Exporting through the configured external tool. You can keep using the game.";
            if(!CreateProcessW(powershell.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
                               script.parent_path().c_str(),&startup,&process))
                return fail("The preset export worker could not start.");
            CloseHandle(process.hThread);process_=process.hProcess;state_=State::running;return true;
        }
        catch(const std::exception &){return fail("The preset export could not start. Your saved expression is unchanged.");}
    }

    void poll()
    {
        if(!process_)return;
        const auto wait=WaitForSingleObject(process_,0);
        if(wait==WAIT_TIMEOUT)return;
        DWORD code=1;
        const bool exited=wait==WAIT_OBJECT_0 && GetExitCodeProcess(process_,&code);
        CloseHandle(process_);process_=nullptr;
        has_details_=export_detail::regular(details_);
        if(exited && code==0 && export_detail::regular(output_/L"manifest.json"))
        {state_=State::complete;message_=body_pose_?"Pose exported and checked.":"Expression exported and checked.";}
        else fail("The preset export did not complete. Your in-game save is unchanged; export details explain the failure.");
    }
private:
    friend struct ExportJobTestAccess;
    HANDLE process_=nullptr;
    State state_=State::idle;
    bool has_details_=false;
    bool body_pose_=false;
    std::filesystem::path output_,details_;
    std::string message_;
    bool fail(const char *message){state_=State::failed;message_=message;return false;}
};
}
