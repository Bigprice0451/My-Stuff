#include "../src/pose_preview_color.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstdlib>

template<class T>using Com=photo_thumbnail::detail::Com<T>;
static void require(bool ok,const char *what)
{if(!ok){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}}
static void check(HRESULT result,const char *what){require(SUCCEEDED(result),what);}
int wmain(int argc,wchar_t **argv)
{
    require(argc==2,"pinned ReShade pixel shader path required");
    ID3D11Device *device_raw=nullptr;ID3D11DeviceContext *context_raw=nullptr;
    check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        &device_raw,nullptr,&context_raw),"create private WARP device");
    Com<ID3D11Device> device(device_raw);Com<ID3D11DeviceContext> context(context_raw);
    ID3DBlob *pixel_raw=nullptr,*vertex_raw=nullptr,*errors=nullptr;
    const auto pixel_result=D3DCompileFromFile(argv[1],nullptr,D3D_COMPILE_STANDARD_FILE_INCLUDE,"main","ps_5_0",0,0,&pixel_raw,&errors);
    if(errors){std::fwrite(errors->GetBufferPointer(),1,errors->GetBufferSize(),stderr);errors->Release();}
    check(pixel_result,"compile actual pinned ReShade GUI pixel shader");Com<ID3DBlob> pixel(pixel_raw);
    const char vertex_code[]=R"(
struct V {float4 pos:SV_POSITION;float4 col:COLOR0;float2 uv:TEXCOORD0;};
V main(uint id:SV_VertexID){V v;v.uv=float2((id<<1)&2,id&2);
v.pos=float4(v.uv*float2(2,-2)+float2(-1,1),0,1);v.col=1;return v;})";
    check(D3DCompile(vertex_code,sizeof(vertex_code),nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&vertex_raw,nullptr),"compile full-screen test triangle");
    Com<ID3DBlob> vertex(vertex_raw);
    ID3D11PixelShader *ps_raw=nullptr;ID3D11VertexShader *vs_raw=nullptr;
    check(device->CreatePixelShader(pixel->GetBufferPointer(),pixel->GetBufferSize(),nullptr,&ps_raw),"create pixel shader");
    check(device->CreateVertexShader(vertex->GetBufferPointer(),vertex->GetBufferSize(),nullptr,&vs_raw),"create vertex shader");
    Com<ID3D11PixelShader> ps(ps_raw);Com<ID3D11VertexShader> vs(vs_raw);
    D3D11_TEXTURE2D_DESC desc{};desc.Width=4;desc.Height=1;desc.MipLevels=1;desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.SampleDesc.Count=1;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D *target_raw=nullptr,*read_raw=nullptr;
    check(device->CreateTexture2D(&desc,nullptr,&target_raw),"create test output");Com<ID3D11Texture2D> target(target_raw);
    ID3D11RenderTargetView *rt_raw=nullptr;check(device->CreateRenderTargetView(target.get(),nullptr,&rt_raw),"create output view");
    Com<ID3D11RenderTargetView> rt(rt_raw);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(device->CreateTexture2D(&desc,nullptr,&read_raw),"create private readback");Com<ID3D11Texture2D> read(read_raw);
    D3D11_SAMPLER_DESC sampler_desc{};sampler_desc.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampler_desc.AddressU=sampler_desc.AddressV=sampler_desc.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sampler_desc.MaxLOD=D3D11_FLOAT32_MAX;
    ID3D11SamplerState *sampler_raw=nullptr;check(device->CreateSamplerState(&sampler_desc,&sampler_raw),"create sampler");
    Com<ID3D11SamplerState> sampler(sampler_raw);
    // The pinned shader uses packoffset(c4) after the vertex projection matrix.
    struct Constants {float projection[16]{};unsigned space=0;float white=0;float padding[2]{};};
    D3D11_BUFFER_DESC cb_desc{};cb_desc.ByteWidth=sizeof(Constants);cb_desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ID3D11Buffer *cb_raw=nullptr;check(device->CreateBuffer(&cb_desc,nullptr,&cb_raw),"create constants");Com<ID3D11Buffer> cb(cb_raw);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vs.get(),nullptr,0);context->PSSetShader(ps.get(),nullptr,0);
    context->PSSetSamplers(0,1,&sampler_raw);context->PSSetConstantBuffers(0,1,&cb_raw);
    D3D11_VIEWPORT viewport{0,0,4,1,0,1};context->RSSetViewports(1,&viewport);
    context->OMSetRenderTargets(1,&rt_raw,nullptr);
    const photo_thumbnail::Image source{4,1,{128,128,128,255,0,0,255,255,255,255,255,255,0,0,0,255}};
    const auto unchanged=source.bgra;
    for(const float white:{20.0f,203.0f,400.0f})for(const auto space:{pose_preview::color::Space::scrgb,pose_preview::color::Space::pq})
    {
        std::vector<float> rgba;require(pose_preview::color::prepare(source,{space,white},rgba),"prepare production HDR pixels");
        desc.Usage=D3D11_USAGE_DEFAULT;desc.CPUAccessFlags=0;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data{rgba.data(),4*4*sizeof(float),0};ID3D11Texture2D *texture_raw=nullptr;
        check(device->CreateTexture2D(&desc,&data,&texture_raw),"upload production pixels");Com<ID3D11Texture2D> texture(texture_raw);
        ID3D11ShaderResourceView *view_raw=nullptr;check(device->CreateShaderResourceView(texture.get(),nullptr,&view_raw),"create sample view");
        Com<ID3D11ShaderResourceView> view(view_raw);context->PSSetShaderResources(0,1,&view_raw);
        Constants constants;constants.space=unsigned(space);constants.white=white;context->UpdateSubresource(cb.get(),0,nullptr,&constants,0,0);
        context->Draw(3,0);context->CopyResource(read.get(),target.get());
        D3D11_MAPPED_SUBRESOURCE mapped{};check(context->Map(read.get(),0,D3D11_MAP_READ,0,&mapped),"read actual shader output");
        const auto *pixels=static_cast<const float *>(mapped.pData);
        const auto nits=[&](float value){return space==pose_preview::color::Space::pq?photo_thumbnail::pq_nits(value):value*80;};
        const float expected_gray=std::pow(128.0f/255,2.2f)*white;
        for(unsigned c=0;c<3;++c)
        {
            require(std::abs(nits(pixels[c])-expected_gray)<.15f,"HDR midgray has correct absolute brightness");
            require(std::abs(nits(pixels[8+c])-white)<.25f,"HDR reference white preserved");
            require(nits(pixels[12+c])<.001f,"black preserved");
        }
        const float red2020[3]={.627403915f,.069097288f,.016391439f};
        for(unsigned c=0;c<3;++c)require(std::abs(nits(pixels[4+c])-white*(space==pose_preview::color::Space::pq?red2020[c]:float(c==0)))<.25f,"primary color gamut preserved");
        context->Unmap(read.get(),0);
        ID3D11ShaderResourceView *none=nullptr;context->PSSetShaderResources(0,1,&none);
    }
    require(source.bgra==unchanged,"source PNG pixels unchanged");
    std::vector<float> invalid{1};require(!pose_preview::color::prepare(source,{},invalid)&&invalid==std::vector<float>{1},"unknown display rejected transactionally");
    context->ClearState();context->Flush();
    std::puts("PASS: production HDR preview pixels through original ReShade GPU shader on WARP; scRGB/PQ midgray, white, black and gamut at 20/203/400 nits.");
}
