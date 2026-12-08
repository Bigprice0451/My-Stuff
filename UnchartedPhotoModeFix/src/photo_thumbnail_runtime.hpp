#pragma once
#include "photo_thumbnail.hpp"
#include <reshade_api.hpp>
#include <dxgi.h>

namespace photo_thumbnail
{
inline bool swapchain_description(std::uint64_t native,DXGI_SWAP_CHAIN_DESC &description)
{
    // ReShade documents get_native() as the borrowed native swapchain. DXGI's
    // HRESULT + explicit output pointer is stable across MSVC and MinGW. Its
    // resource-by-value virtual return is not; never use get_back_buffer here.
    if(!native)return false;
    return SUCCEEDED(reinterpret_cast<IDXGISwapChain *>(native)->GetDesc(&description));
}

inline bool screenshot_format(DXGI_FORMAT format,Format &pixels)
{
    switch(format)
    {
    case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:pixels=Format::rgba8;return true;
    case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:pixels=Format::bgra8;return true;
    case DXGI_FORMAT_R10G10B10A2_UNORM:pixels=Format::rgba10;return true;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:pixels=Format::rgba16f;return true;
    default:return false;
    }
}

template<class Runtime>
bool read_screenshot(Runtime &runtime,reshade::api::color_space color,Image &image,Crop crop={})
{
    const auto api=runtime.get_device()->get_api();
    if(api!=reshade::api::device_api::d3d11&&api!=reshade::api::device_api::d3d12)return false;
    DXGI_SWAP_CHAIN_DESC description{};
    Format pixels;
    if(!swapchain_description(runtime.get_native(),description)||!screenshot_format(description.BufferDesc.Format,pixels))return false;
    Transfer transfer;
    switch(color)
    {
    case reshade::api::color_space::srgb:transfer=Transfer::srgb;break;
    case reshade::api::color_space::scrgb:transfer=Transfer::linear_scrgb;break;
    case reshade::api::color_space::hdr10_pq:transfer=Transfer::pq2020;break;
    default:return false;
    }
    std::uint32_t width=0,height=0;runtime.get_screenshot_width_and_height(&width,&height);
    if(!width||!height||width>16384||height>16384||description.BufferDesc.Width!=width||description.BufferDesc.Height!=height)return false;
    const auto bytes=std::size_t{width}*height*pixel_bytes(pixels);
    if(bytes>256*1024*1024)return false;
    try
    {
        std::vector<std::uint8_t> buffer(bytes);
        if(!runtime.capture_screenshot(buffer.data()))return false;
        DXGI_SWAP_CHAIN_DESC after{};
        if(!swapchain_description(runtime.get_native(),after)||after.BufferDesc.Width!=width||after.BufferDesc.Height!=height||
           after.BufferDesc.Format!=description.BufferDesc.Format)return false;
        if(!crop.width&&!crop.height)crop={0,0,width,height};
        return make(buffer,width,height,pixels,transfer,crop,256,image);
    }
    catch(const std::bad_alloc &){return false;}
}
}
