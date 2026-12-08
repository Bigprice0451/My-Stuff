#pragma once
#include "photo_thumbnail.hpp"
#include <string>
#include <string_view>

namespace pose_preview
{
// The decoder bounds encoded bytes, decoded source dimensions and display
// dimensions independently. It never allocates a full-size source RGBA bitmap.
inline bool decode(const std::filesystem::path &path,photo_thumbnail::Image &result)
{
    std::error_code error;const auto size=std::filesystem::file_size(path,error);
    if(error||size<24||size>8*1024*1024)return false;
    photo_thumbnail::detail::Apartment apartment;if(!apartment.available())return false;
    IWICImagingFactory *raw=nullptr;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
        IID_IWICImagingFactory,reinterpret_cast<void**>(&raw))))return false;
    photo_thumbnail::detail::Com<IWICImagingFactory> factory(raw);
    IWICBitmapDecoder *decoder_raw=nullptr;
    if(FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,
        WICDecodeMetadataCacheOnDemand,&decoder_raw)))return false;
    photo_thumbnail::detail::Com<IWICBitmapDecoder> decoder(decoder_raw);
    GUID container{};UINT frames=0;
    if(FAILED(decoder->GetContainerFormat(&container))||container!=GUID_ContainerFormatPng||
        FAILED(decoder->GetFrameCount(&frames))||frames!=1)return false;
    IWICBitmapFrameDecode *frame_raw=nullptr;
    if(FAILED(decoder->GetFrame(0,&frame_raw)))return false;
    photo_thumbnail::detail::Com<IWICBitmapFrameDecode> frame(frame_raw);
    UINT width=0,height=0;
    if(FAILED(frame->GetSize(&width,&height))||!width||!height||width>4096||height>4096)return false;
    const double factor=std::min({1.0,320.0/width,320.0/height});
    photo_thumbnail::Image image;
    image.width=std::max(1u,unsigned(std::lround(width*factor)));
    image.height=std::max(1u,unsigned(std::lround(height*factor)));
    IWICBitmapScaler *scaler_raw=nullptr;
    if(FAILED(factory->CreateBitmapScaler(&scaler_raw)))return false;
    photo_thumbnail::detail::Com<IWICBitmapScaler> scaler(scaler_raw);
    if(FAILED(scaler->Initialize(frame.get(),image.width,image.height,WICBitmapInterpolationModeFant)))return false;
    IWICFormatConverter *converter_raw=nullptr;
    if(FAILED(factory->CreateFormatConverter(&converter_raw)))return false;
    photo_thumbnail::detail::Com<IWICFormatConverter> converter(converter_raw);
    if(FAILED(converter->Initialize(scaler.get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,
        nullptr,0,WICBitmapPaletteTypeCustom)))return false;
    image.bgra.resize(std::size_t(image.width)*image.height*4);
    if(FAILED(converter->CopyPixels(nullptr,image.width*4,UINT(image.bgra.size()),image.bgra.data())))return false;
    result=std::move(image);return true;
}

struct Texture {std::uint64_t resource=0,view=0;};
struct Backend
{
    void *context=nullptr;
    bool (*upload)(void *,const photo_thumbnail::Image &,Texture &)=nullptr;
    void (*wait_idle)(void *)=nullptr;
    void (*destroy)(void *,Texture)=nullptr;
    explicit operator bool() const{return context&&upload&&wait_idle&&destroy;}
};
struct Preview {Texture texture;unsigned width=0,height=0;};

// Used only on the overlay thread. At most one preview image is submitted per
// frame. Eviction waits for previous GPU draws before freeing a view; ordinary
// cache hits neither read files nor synchronize the queue. Missing/corrupt PNGs
// are also cached, so a tooltip cannot retry disk access every frame.
class Cache
{
public:
    static constexpr std::size_t capacity=16; // 6.25 MiB SDR or 25 MiB HDR, at 320x320.
    Cache()=default;
    Cache(const Cache &)=delete;
    Cache &operator=(const Cache &)=delete;
    bool bind(Backend backend)
    {
        if(!backend)return false;
        if(backend_.context&&backend_.context!=backend.context)return false;
        backend_=backend;return true;
    }
    const Preview *get(const std::filesystem::path &path)
    {
        if(!backend_||path.empty())return nullptr;
        for(auto &entry:entries_)if(entry.used&&entry.path==path)
        {entry.last=++serial_;return entry.preview.texture.view?&entry.preview:nullptr;}
        auto *chosen=&entries_[0];
        for(auto &entry:entries_)
        {if(!entry.used){chosen=&entry;break;}if(entry.last<chosen->last)chosen=&entry;}
        if(chosen->preview.texture.resource)
        {backend_.wait_idle(backend_.context);backend_.destroy(backend_.context,chosen->preview.texture);}
        *chosen={};chosen->used=true;chosen->path=path;chosen->last=++serial_;
        photo_thumbnail::Image image;
        if(!decode(path,image))return nullptr;
        Texture texture;
        if(!backend_.upload(backend_.context,image,texture))return nullptr;
        chosen->preview={texture,image.width,image.height};return &chosen->preview;
    }
    void clear(void *owner)
    {
        if(!backend_||backend_.context!=owner)return;
        bool allocated=false;for(const auto &entry:entries_)allocated|=entry.preview.texture.resource!=0;
        if(allocated)backend_.wait_idle(backend_.context);
        for(auto &entry:entries_)
        {if(entry.preview.texture.resource)backend_.destroy(backend_.context,entry.preview.texture);entry={};}
        backend_={};serial_=0;
    }
private:
    struct Entry {bool used=false;std::filesystem::path path;Preview preview;std::uint64_t last=0;};
    std::array<Entry,capacity> entries_{};Backend backend_{};std::uint64_t serial_=0;
};

inline bool matches(std::string_view label,std::string_view query)
{
    // Product filenames and searchable catalog labels are ASCII; original UTF-8
    // names are retained for display. Non-ASCII bytes compare without rewriting.
    const auto lower=[](unsigned char c){return c>='A'&&c<='Z'?unsigned(c-'A'+'a'):unsigned(c);};
    return std::search(label.begin(),label.end(),query.begin(),query.end(),
        [&](unsigned char a,unsigned char b){return lower(a)==lower(b);})!=label.end();
}
} // namespace pose_preview
