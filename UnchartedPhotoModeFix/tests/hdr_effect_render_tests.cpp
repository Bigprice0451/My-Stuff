// Renders the actual deployed FX bytecode on a private CPU/WARP device. The FX
// was compiled with startup colour space 0; runtime uniforms must still handle
// PQ, scRGB and bypass. No game, physical GPU or display settings are touched.
#include <d3d11.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
static unsigned checks=0;
static void require(bool condition,const char *message)
{ ++checks; if(!condition) { std::cerr<<message<<'\n'; std::exit(1); } }
static void check(HRESULT result,const char *message) { require(SUCCEEDED(result),message); }
static std::vector<char> read(const std::filesystem::path &path)
{
    std::ifstream input(path,std::ios::binary);
    require(bool(input),"missing actual compiled shader");
    return {std::istreambuf_iterator<char>(input),{}};
}
static float pq(float nits)
{
    const double p=std::pow(nits/10000.,.1593017578125);
    return float(std::pow((.8359375+18.8515625*p)/(1+18.6875*p),78.84375));
}
static float decode(float value)
{
    const double p=std::pow(std::max(value,0.f),1./78.84375);
    return float(10000.*std::pow(std::max(p-.8359375,0.)/(18.8515625-18.6875*p),1./.1593017578125));
}
int main(int argc,char **argv)
{
    require(argc==2,"compiled FX directory required");
    const std::filesystem::path folder(argv[1]);
    const auto pixel=read(folder/"F__HighlightPS.cso"),vertex=read(folder/"F__FullscreenVS.cso");
    std::map<std::string,unsigned> offsets;
    std::ifstream layout(folder/"uniform-layout.txt"); std::string name; unsigned offset=0;
    while(layout>>name>>offset) offsets[name]=offset;
    require(offsets.contains("OutputEncoding") && offsets.contains("PeakNits") && offsets.contains("KneeFraction") && offsets.contains("KneeSignal"),"runtime uniforms missing");
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"create private WARP device");
    ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11VertexShader> vs;
    check(device->CreatePixelShader(pixel.data(),pixel.size(),nullptr,&ps),"create actual FX pixel shader");
    check(device->CreateVertexShader(vertex.data(),vertex.size(),nullptr,&vs),"create actual FX vertex shader");
    D3D11_TEXTURE2D_DESC desc{}; desc.Width=4; desc.Height=1; desc.MipLevels=desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count=1; desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target,readback; ComPtr<ID3D11RenderTargetView> rtv;
    check(device->CreateTexture2D(&desc,nullptr,&target),"create output");
    check(device->CreateRenderTargetView(target.Get(),nullptr,&rtv),"create output view");
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(device->CreateTexture2D(&desc,nullptr,&readback),"create readback");
    D3D11_SAMPLER_DESC sampler_desc{}; sampler_desc.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampler_desc.AddressU=sampler_desc.AddressV=sampler_desc.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.MaxLOD=D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> sampler;
    check(device->CreateSamplerState(&sampler_desc,&sampler),"create sampler");
    std::array<std::byte,256> constants{};
    D3D11_BUFFER_DESC cb_desc{}; cb_desc.ByteWidth=constants.size(); cb_desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> cb; check(device->CreateBuffer(&cb_desc,nullptr,&cb),"create uniforms");
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vs.Get(),nullptr,0); context->PSSetShader(ps.Get(),nullptr,0);
    auto *sampler_pointer=sampler.Get(); auto *cb_pointer=cb.Get(); auto *target_pointer=rtv.Get();
    context->PSSetSamplers(0,1,&sampler_pointer); context->PSSetConstantBuffers(0,1,&cb_pointer);
    context->OMSetRenderTargets(1,&target_pointer,nullptr);
    D3D11_VIEWPORT viewport{0,0,4,1,0,1}; context->RSSetViewports(1,&viewport);
    const auto uniform=[&](const char *key,const auto &value) {
        require(offsets.at(key)+sizeof(value)<=constants.size(),"uniform exceeds test buffer");
        std::memcpy(constants.data()+offsets.at(key),&value,sizeof(value));
    };
    // Actual output, not a mirrored implementation-only assertion: changing
    // either UI value must change bright pixels while leaving a dark pixel exact.
    for(int encoding:{0,1,2,3,4}) for(float peak:{430.f,1000.f}) for(float knee:{.3f,.9f}) for(int pattern:{0,1,2})
    {
        std::array<float,16> pixels{};
        const std::array<float,4> values=pattern==1 ?
            std::array<float,4>{40.f,peak*knee-.1f,peak*knee,peak*knee+.1f} :
            std::array<float,4>{40.f,300.f,1000.f,2500.f};
        for(int i=0;i<4;++i) for(int c=0;c<4;++c)
            {
            const float nits=values[i]*(pattern==2 ? (c==0?1.f:c==1?.5f:.1f) : 1.f);
            pixels[i*4+c]=c==3 ? .75f : encoding==3 ? pq(nits) : nits/80.f;
        }
        desc.Usage=D3D11_USAGE_DEFAULT; desc.CPUAccessFlags=0; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels.data(),sizeof(pixels),0};
        ComPtr<ID3D11Texture2D> input; ComPtr<ID3D11ShaderResourceView> view;
        check(device->CreateTexture2D(&desc,&data,&input),"create HDR input");
        check(device->CreateShaderResourceView(input.Get(),nullptr,&view),"create input view");
        auto *input_pointer=view.Get(); context->PSSetShaderResources(0,1,&input_pointer);
        uniform("OutputEncoding",encoding); uniform("PeakNits",peak); uniform("KneeFraction",knee);
        const float signal=encoding==3 ? pq(peak*knee)-.00001f : encoding==2 ? peak*knee/80.f : 0.f;
        uniform("KneeSignal",signal);
        context->UpdateSubresource(cb.Get(),0,nullptr,constants.data(),0,0);
        context->Draw(3,0); context->CopyResource(readback.Get(),target.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(context->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped),"read shader result");
        const auto *result=static_cast<const float *>(mapped.pData);
        for(int i=0;i<4;++i)
        {
            require(std::abs(result[i*4+3]-.75f)<.00001f,"alpha changed");
            if(encoding!=2 && encoding!=3)
                require(result[i*4]==pixels[i*4],"SDR/unknown/unsupported output changed");
            else if(i==0)
                require(result[0]==pixels[0],"shadow was changed");
            else
            {
                const float nits=encoding==3 ? decode(result[i*4]) : result[i*4]*80.f;
                const float boundary=peak*knee;
                const float expected=values[i]<=boundary ? values[i] : boundary+(peak-boundary)*(1-std::exp(-(values[i]-boundary)/(peak-boundary)));
                require(std::abs(nits-expected)<.5f,"actual highlight did not respond to encoding/peak/knee");
                for(int c=1;c<3;++c)
                {
                    const float channel=encoding==3 ? decode(result[i*4+c]) : result[i*4+c]*80.f;
                    const float ratio=pattern==2 ? (c==1?.5f:.1f) : 1.f;
                    require(std::abs(channel-expected*ratio)<.5f,"highlight chromaticity changed");
                }
            }
        }
        context->Unmap(readback.Get(),0);
        ID3D11ShaderResourceView *none=nullptr; context->PSSetShaderResources(0,1,&none);
    }
    std::cout<<"Actual FX WARP rendering: "<<checks<<" checks passed. Game/display acceptance remains separate.\n";
}
