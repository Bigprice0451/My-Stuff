#pragma once
#include "photo_thumbnail_runtime.hpp"
#include <filesystem>
#include <fstream>
#include <iomanip>

namespace hdr_highlights
{
// Explicit, one-shot readback after presentation. A named event lets the
// maintainer request evidence without injecting calls or taking game input.
// Idle cost is one zero-time event poll per second. No per-frame readbacks.
class CaptureDiagnostic
{
public:
    ~CaptureDiagnostic(){if(event_)CloseHandle(event_);}
    void initialize(const wchar_t *configuration)
    {
        directory_=std::filesystem::path(configuration).parent_path()/L"PhotoStudioDiagnostics";
        wchar_t name[96]{};
        swprintf_s(name,96,L"Local\\ChloePhotoStudio.HdrCapture.%lu",GetCurrentProcessId());
        if(!event_)event_=CreateEventW(nullptr,FALSE,FALSE,name);
    }
    void poll(reshade::api::effect_runtime &runtime,reshade::api::color_space color,
              float peak,float knee,int encoding,bool enabled,bool rendered)
    {
        const auto now=GetTickCount64();
        if(!event_||now<next_poll_)return;
        next_poll_=now+1000;
        if(WaitForSingleObject(event_,0)!=WAIT_OBJECT_0)return;
        try
        {
            DXGI_SWAP_CHAIN_DESC description{};photo_thumbnail::Format format;
            std::uint32_t width=0,height=0;
            runtime.get_screenshot_width_and_height(&width,&height);
            if(!photo_thumbnail::swapchain_description(runtime.get_native(),description)||
               !photo_thumbnail::screenshot_format(description.BufferDesc.Format,format)||
               !width||!height||width>16384||height>16384||
               description.BufferDesc.Width!=width||description.BufferDesc.Height!=height)
                return report(false);
            const auto bytes=std::size_t{width}*height*photo_thumbnail::pixel_bytes(format);
            if(bytes>256*1024*1024)return report(false);
            std::vector<std::uint8_t> pixels(bytes);
            if(!runtime.capture_screenshot(pixels.data()))return report(false);
            DXGI_SWAP_CHAIN_DESC after{};
            if(!photo_thumbnail::swapchain_description(runtime.get_native(),after)||
               after.BufferDesc.Width!=width||after.BufferDesc.Height!=height||
               after.BufferDesc.Format!=description.BufferDesc.Format)return report(false);
            std::filesystem::create_directories(directory_);
            const auto stem=L"hdr-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(now);
            const auto raw=directory_/(stem+L".raw"),json=directory_/(stem+L".json");
            std::ofstream data(raw,std::ios::binary|std::ios::trunc);
            data.write(reinterpret_cast<const char *>(pixels.data()),pixels.size());data.close();
            if(!data){std::filesystem::remove(raw);return report(false);}
            std::ofstream metadata(json,std::ios::trunc);
            metadata<<std::setprecision(9)<<"{\n  \"width\": "<<width<<", \"height\": "<<height
                <<", \"dxgi_format\": "<<static_cast<unsigned>(description.BufferDesc.Format)
                <<", \"color_space\": "<<static_cast<unsigned>(color)
                <<",\n  \"peak_nits\": "<<peak<<", \"knee_fraction\": "<<knee
                <<", \"encoding\": "<<encoding<<", \"enabled\": "<<(enabled?"true":"false")
                <<", \"recently_rendered\": "<<(rendered?"true":"false")<<"\n}\n";
            metadata.close();
            if(!metadata){std::filesystem::remove(raw);std::filesystem::remove(json);return report(false);}
            report(true);
        }
        catch(const std::exception &){report(false);}
    }
private:
    HANDLE event_=nullptr;
    ULONGLONG next_poll_=0;
    std::filesystem::path directory_;
    static void report(bool success)
    {
        reshade::log::message(success?reshade::log::level::info:reshade::log::level::warning,
            success?"Photo Studio HDR diagnostic saved raw output and metadata.":
                    "Photo Studio HDR diagnostic could not capture a stable supported output.");
    }
};
}
