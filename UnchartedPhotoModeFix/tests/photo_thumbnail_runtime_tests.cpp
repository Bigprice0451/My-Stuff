#include "../src/photo_thumbnail_runtime.hpp"
#include <d3d11.h>
#include <cstdio>
#include <cstdlib>

static void require(bool value,const char *message)
{if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
struct Device {reshade::api::device_api get_api(){return reshade::api::device_api::d3d11;}};
struct Runtime
{
    Device device;IDXGISwapChain *swapchain=nullptr;
    unsigned width=16,height=8,captures=0;bool available=true;
    Device *get_device(){return &device;}
    std::uint64_t get_native(){return reinterpret_cast<std::uint64_t>(swapchain);}
    void get_screenshot_width_and_height(unsigned *w,unsigned *h){*w=width;*h=height;}
    bool capture_screenshot(void *output)
    {
        ++captures;if(!available)return false;
        auto *bytes=static_cast<std::uint8_t *>(output);
        for(unsigned i=0;i<width*height;++i){bytes[i*4]=192;bytes[i*4+1]=64;bytes[i*4+2]=32;bytes[i*4+3]=255;}
        return true;
    }
};
int main()
{
    // An invisible, privately owned Windows/DXGI swapchain. No foreground input,
    // game resources or user windows are used. COM GetDesc is the real native
    // API; the screenshot pixels below are a deterministic API fixture.
    HWND window=CreateWindowExW(0,L"STATIC",L"Photo thumbnail verification",WS_POPUP,0,0,16,8,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(window!=nullptr,"private hidden test window created");
    DXGI_SWAP_CHAIN_DESC description{};
    description.BufferDesc.Width=16;description.BufferDesc.Height=8;description.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    description.SampleDesc.Count=1;description.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;description.BufferCount=1;
    description.OutputWindow=window;description.Windowed=TRUE;description.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
    ID3D11Device *device=nullptr;IDXGISwapChain *swapchain=nullptr;
    require(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        &description,&swapchain,&device,nullptr,nullptr)),"actual WARP swapchain created");
    Runtime runtime;runtime.swapchain=swapchain;photo_thumbnail::Image image;
    require(photo_thumbnail::read_screenshot(runtime,reshade::api::color_space::srgb,image),"production thumbnail path reads native DXGI description");
    require(image.width==256&&image.height==128&&image.bgra[0]==32&&image.bgra[1]==64&&image.bgra[2]==192,"native format and fixture pixels produce correct thumbnail");
    runtime.width=17;require(!photo_thumbnail::read_screenshot(runtime,reshade::api::color_space::srgb,image)&&runtime.captures==1,"resize disagreement refuses readback");
    runtime.width=16;runtime.available=false;
    require(!photo_thumbnail::read_screenshot(runtime,reshade::api::color_space::srgb,image),"readback error cannot publish an image");
    require(!photo_thumbnail::read_screenshot(runtime,reshade::api::color_space::unknown,image),"unknown transfer fails safely");
    photo_thumbnail::Format pixels;
    require(photo_thumbnail::screenshot_format(DXGI_FORMAT_R10G10B10A2_UNORM,pixels)&&pixels==photo_thumbnail::Format::rgba10,"HDR10 packing retained");
    require(photo_thumbnail::screenshot_format(DXGI_FORMAT_R16G16B16A16_FLOAT,pixels)&&pixels==photo_thumbnail::Format::rgba16f,"scRGB packing retained");
    require(photo_thumbnail::screenshot_format(DXGI_FORMAT_B8G8R8A8_UNORM,pixels)&&pixels==photo_thumbnail::Format::bgra8,"BGRA packing retained");
    require(!photo_thumbnail::screenshot_format(DXGI_FORMAT_UNKNOWN,pixels),"unsupported packing rejected");
    swapchain->Release();device->Release();DestroyWindow(window);
    std::puts("PASS: production thumbnail adapter, actual hidden native DXGI swapchain, pixel packing, resize/error guards; no by-value ReShade resource calls.");
}
