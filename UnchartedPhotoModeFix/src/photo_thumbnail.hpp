#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <wincodec.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace photo_thumbnail
{
enum class Format { rgba8,bgra8,rgba10,bgra10,rgba16f };
enum class Transfer { srgb,linear_scrgb,pq2020 };
struct Crop { unsigned x=0,y=0,width=0,height=0; };
struct Image { unsigned width=0,height=0;std::vector<std::uint8_t> bgra; };
inline unsigned pixel_bytes(Format format){return format==Format::rgba16f?8:4;}
inline float half_float(std::uint16_t bits)
{
    const unsigned exponent=(bits>>10)&31,mantissa=bits&1023;
    const float magnitude=exponent==31?0.0f:exponent==0?std::ldexp(float(mantissa),-24):std::ldexp(1.0f+mantissa/1024.0f,int(exponent)-15);
    return bits&0x8000?-magnitude:magnitude;
}
inline std::array<float,3> unpack(std::span<const std::uint8_t> bytes,Format format)
{
    std::array<float,3> value{};
    if(format==Format::rgba16f)
    {
        for(unsigned i=0;i<3;++i){std::uint16_t bits=0;std::memcpy(&bits,bytes.data()+i*2,2);value[i]=half_float(bits);}
    }
    else if(format==Format::rgba10||format==Format::bgra10)
    {
        std::uint32_t bits=0;std::memcpy(&bits,bytes.data(),4);
        for(unsigned i=0;i<3;++i)value[i]=float((bits>>(i*10))&1023)/1023;
    }
    else for(unsigned i=0;i<3;++i)value[i]=bytes[i]/255.0f;
    if(format==Format::bgra8||format==Format::bgra10)std::swap(value[0],value[2]);
    return value;
}
inline float srgb_encode(float value)
{value=std::clamp(value,0.0f,1.0f);return value<=.0031308f?value*12.92f:1.055f*std::pow(value,1.0f/2.4f)-.055f;}
inline float pq_nits(float value)
{
    // ST2084 inverse EOTF, also used by the pinned ReShade HDR screenshot path.
    const float power=std::pow(std::clamp(value,0.0f,1.0f),1.0f/78.84375f);
    return 10000*std::pow(std::max(power-.8359375f,0.0f)/std::max(18.8515625f-18.6875f*power,1e-6f),1.0f/.1593017578125f);
}
inline std::array<float,3> display_rgb(std::array<float,3> value,Transfer transfer)
{
    if(transfer==Transfer::srgb)return value;
    if(transfer==Transfer::pq2020)
    {
        for(float &channel:value)channel=pq_nits(channel)/203.0f;
        const auto c=value;
        value={1.660491f*c[0]-.587641f*c[1]-.072850f*c[2],
               -.124550f*c[0]+1.132900f*c[1]-.008349f*c[2],
               -.018151f*c[0]-.100579f*c[1]+1.118730f*c[2]};
    }
    else for(float &channel:value)channel*=80.0f/203.0f;
    // Thumbnails are SDR previews only. A shared scale preserves hue while
    // compressing HDR highlights; neither game exposure nor saved face changes.
    const float peak=std::max({value[0],value[1],value[2],0.0f});
    for(float &channel:value)channel=srgb_encode(channel/(1.0f+peak));
    return value;
}
inline bool make(std::span<const std::uint8_t> pixels,unsigned width,unsigned height,
                 Format format,Transfer transfer,Crop crop,unsigned edge,Image &result)
{
    const auto stride=pixel_bytes(format);
    if(!width||!height||width>16384||height>16384||!edge||edge>512||
       !crop.width||!crop.height||crop.x>=width||crop.y>=height||
       crop.width>width-crop.x||crop.height>height-crop.y||
       pixels.size()!=std::size_t(width)*height*stride)return false;
    Image candidate;
    const double scale=std::min(double(edge)/crop.width,double(edge)/crop.height);
    candidate.width=std::max(1u,unsigned(std::lround(crop.width*scale)));
    candidate.height=std::max(1u,unsigned(std::lround(crop.height*scale)));
    candidate.bgra.resize(std::size_t(candidate.width)*candidate.height*4);
    for(unsigned y=0;y<candidate.height;++y)for(unsigned x=0;x<candidate.width;++x)
    {
        const float sx=std::clamp((x+.5f)*crop.width/candidate.width-.5f,0.0f,float(crop.width-1));
        const float sy=std::clamp((y+.5f)*crop.height/candidate.height-.5f,0.0f,float(crop.height-1));
        const unsigned x0=unsigned(sx),y0=unsigned(sy),x1=std::min(x0+1,crop.width-1),y1=std::min(y0+1,crop.height-1);
        const auto sample=[&](unsigned px,unsigned py){return unpack(pixels.subspan((std::size_t(py+crop.y)*width+px+crop.x)*stride,stride),format);};
        const auto a=sample(x0,y0),b=sample(x1,y0),c=sample(x0,y1),d=sample(x1,y1);
        std::array<float,3> rgb{};
        for(unsigned channel=0;channel<3;++channel)
            rgb[channel]=(a[channel]*(1-(sx-x0))+b[channel]*(sx-x0))*(1-(sy-y0))+
                         (c[channel]*(1-(sx-x0))+d[channel]*(sx-x0))*(sy-y0);
        rgb=display_rgb(rgb,transfer);
        auto *out=candidate.bgra.data()+(std::size_t(y)*candidate.width+x)*4;
        for(unsigned channel=0;channel<3;++channel)out[2-channel]=std::uint8_t(std::lround(std::clamp(rgb[channel],0.0f,1.0f)*255));
        out[3]=255;
    }
    result=std::move(candidate);return true;
}
namespace detail
{
template<class T> struct Release {void operator()(T *object) const {if(object)object->Release();}};
template<class T> using Com=std::unique_ptr<T,Release<T>>;
struct Apartment
{
    HRESULT status=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment(){if(SUCCEEDED(status))CoUninitialize();}
    bool available() const {return SUCCEEDED(status)||status==RPC_E_CHANGED_MODE;}
};
}
inline bool encode_png(const Image &image,std::vector<std::uint8_t> &bytes)
{
    if(!image.width||!image.height||image.width>512||image.height>512||image.bgra.size()!=std::size_t(image.width)*image.height*4)return false;
    detail::Apartment apartment;if(!apartment.available())return false;
    IWICImagingFactory *factory_raw=nullptr;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_IWICImagingFactory,reinterpret_cast<void**>(&factory_raw))))return false;
    detail::Com<IWICImagingFactory> factory(factory_raw);
    IStream *stream_raw=nullptr;if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream_raw)))return false;
    detail::Com<IStream> stream(stream_raw);
    IWICBitmapEncoder *encoder_raw=nullptr;if(FAILED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder_raw)))return false;
    detail::Com<IWICBitmapEncoder> encoder(encoder_raw);
    if(FAILED(encoder->Initialize(stream.get(),WICBitmapEncoderNoCache)))return false;
    IWICBitmapFrameEncode *frame_raw=nullptr;if(FAILED(encoder->CreateNewFrame(&frame_raw,nullptr)))return false;
    detail::Com<IWICBitmapFrameEncode> frame(frame_raw);
    auto format=GUID_WICPixelFormat32bppBGRA;
    if(FAILED(frame->Initialize(nullptr))||FAILED(frame->SetSize(image.width,image.height))||
       FAILED(frame->SetPixelFormat(&format))||format!=GUID_WICPixelFormat32bppBGRA||
       FAILED(frame->WritePixels(image.height,image.width*4,UINT(image.bgra.size()),const_cast<BYTE*>(image.bgra.data())))||
       FAILED(frame->Commit())||FAILED(encoder->Commit()))return false;
    STATSTG stat{};if(FAILED(stream->Stat(&stat,STATFLAG_NONAME))||!stat.cbSize.QuadPart||stat.cbSize.QuadPart>4*1024*1024)return false;
    if(FAILED(stream->Seek({},STREAM_SEEK_SET,nullptr)))return false;
    std::vector<std::uint8_t> candidate(std::size_t(stat.cbSize.QuadPart));ULONG read=0;
    if(FAILED(stream->Read(candidate.data(),ULONG(candidate.size()),&read))||read!=candidate.size())return false;
    bytes=std::move(candidate);return true;
}
// Own the CREATE_NEW file through the caller's store transaction. Rollback
// marks this exact open file for deletion; it never removes a reused pathname.
// No sharing also prevents replacement before the saved store references it.
class PendingPng
{
public:
    PendingPng()=default;
    PendingPng(const PendingPng &)=delete;
    PendingPng &operator=(const PendingPng &)=delete;
    ~PendingPng(){rollback();}
    bool create(const std::filesystem::path &path,const Image &image)
    {
        if(file_!=INVALID_HANDLE_VALUE)return false;
        std::vector<std::uint8_t> bytes;if(!encode_png(image,bytes))return false;
        file_=CreateFileW(path.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file_==INVALID_HANDLE_VALUE)return false;
        DWORD written=0;
        if(WriteFile(file_,bytes.data(),DWORD(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(file_))return true;
        rollback();return false;
    }
    bool rollback() noexcept
    {
        if(file_==INVALID_HANDLE_VALUE)return true;
        FILE_DISPOSITION_INFO disposition{TRUE};
        const bool removed=SetFileInformationByHandle(file_,FileDispositionInfo,&disposition,sizeof(disposition))!=FALSE;
        CloseHandle(file_);file_=INVALID_HANDLE_VALUE;return removed;
    }
    void commit() noexcept
    {if(file_!=INVALID_HANDLE_VALUE){CloseHandle(file_);file_=INVALID_HANDLE_VALUE;}}
private:
    HANDLE file_=INVALID_HANDLE_VALUE;
};
inline bool save_new(const std::filesystem::path &path,const Image &image)
{
    PendingPng file;if(!file.create(path,image))return false;
    file.commit();return true;
}
}
