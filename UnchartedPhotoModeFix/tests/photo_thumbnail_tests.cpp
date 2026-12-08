#include "../src/photo_thumbnail.hpp"
#include "../src/native_face_thumbnail_guard.hpp"
#include <cstdio>
#include <cstdlib>

using namespace photo_thumbnail;
static void require(bool value,const char *message)
{if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}

static void capture_identity_tests()
{
    struct Expression {bool frozen=true;std::uint32_t epoch=7;int selected=-1;std::uint64_t native_saved_id=0;};
    struct Gaze {bool enabled=false;std::uint32_t epoch=11;std::uint64_t applied=29;};
    native_face::ThumbnailGuard guard{7,11,9,29};Expression expression;Gaze gaze;
    native_face::Status capture{native_face::State::complete,7,native_face::required_segments,9,40,-1,0x200000,0};
    require(guard.same_session(expression,gaze)&&guard.native_complete(capture)&&guard.same_completed_capture(capture,capture),"stable completed native capture accepted");
    expression.frozen=false;require(!guard.same_session(expression,gaze),"thaw during GPU readback rejected");expression.frozen=true;
    ++expression.epoch;require(!guard.same_session(expression,gaze),"new actor/session rejected");--expression.epoch;
    expression.selected=2;require(!guard.same_session(expression,gaze),"custom face applied during readback rejected");expression.selected=-1;
    expression.native_saved_id=3;require(!guard.same_session(expression,gaze),"saved face applied during readback rejected");expression.native_saved_id=0;
    gaze.enabled=true;require(!guard.same_session(expression,gaze),"gaze enabled during readback rejected");gaze.enabled=false;
    ++gaze.applied;require(!guard.same_session(expression,gaze),"gaze applied then disabled during readback still rejected");--gaze.applied;
    ++gaze.epoch;require(!guard.same_session(expression,gaze),"recreated gaze session rejected");
    for(unsigned field=0;field<8;++field)
    {
        auto changed=capture;
        switch(field)
        {
        case 0:++changed.epoch;break;
        case 1:++changed.request_id;break;
        case 2:++changed.update_serial;break;
        case 3:++changed.frame_key;break;
        case 4:changed.state=native_face::State::invalidated;break;
        case 5:changed.segments=1;break;
        case 6:changed.expression_index=0;break;
        case 7:changed.native_saved_id=1;break;
        }
        require(!guard.same_completed_capture(capture,changed),"changed source/capture identity cannot reuse a thumbnail");
    }
}

int main()
{
    capture_identity_tests();
    const std::array<std::uint8_t,16> source{255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255};
    Image image;
    require(make(source,2,2,Format::rgba8,Transfer::srgb,{0,0,2,2},2,image),"RGBA source accepted");
    const std::array<std::uint8_t,16> bgra{0,0,255,255,0,255,0,255,255,0,0,255,255,255,255,255};
    require(std::equal(image.bgra.begin(),image.bgra.end(),bgra.begin()),"RGBA converted to BGRA without channel swap errors");
    Image same;require(make(bgra,2,2,Format::bgra8,Transfer::srgb,{0,0,2,2},2,same)&&same.bgra==image.bgra,"BGRA input has same colors");
    Image cropped;require(make(source,2,2,Format::rgba8,Transfer::srgb,{1,0,1,2},4,cropped)&&cropped.width==2&&cropped.height==4,"crop aspect is preserved");
    require(cropped.bgra[1]==255&&cropped.bgra[2]==0,"crop starts at selected source column");
    const auto preserved=image.bgra;
    for(const auto crop:std::array<Crop,5>{{{0,0,0,1},{0,0,1,0},{2,0,1,1},{0,2,1,1},{1,1,2,2}}})
        require(!make(source,2,2,Format::rgba8,Transfer::srgb,crop,2,image)&&image.bgra==preserved,"invalid crop is atomic");
    require(!make(std::span(source).first(15),2,2,Format::rgba8,Transfer::srgb,{0,0,2,2},2,image),"truncated pixel buffer rejected");
    require(!make(source,2,2,Format::rgba8,Transfer::srgb,{0,0,2,2},513,image),"bounded thumbnail size");
    const std::uint32_t packed=1023u|(512u<<10)|(3u<<30);std::array<std::uint8_t,4> ten{};std::memcpy(ten.data(),&packed,4);
    require(make(ten,1,1,Format::rgba10,Transfer::srgb,{0,0,1,1},1,same)&&same.bgra[2]==255&&same.bgra[1]==128&&same.bgra[0]==0,"10-bit channel unpacking");
    require(make(ten,1,1,Format::bgra10,Transfer::srgb,{0,0,1,1},1,same)&&same.bgra[0]==255&&same.bgra[2]==0,"10-bit BGRA order");
    require(half_float(0x3c00)==1&&half_float(0xc000)==-2&&half_float(0x7c00)==0&&half_float(0x7e00)==0,"half floats and invalid HDR values");
    require(std::abs(pq_nits(.5080784f)-100)<.02f&&std::abs(pq_nits(1)-10000)<1&&pq_nits(0)==0,"PQ reference luminance");
    const auto gray=display_rgb({.5080784f,.5080784f,.5080784f},Transfer::pq2020);
    require(std::abs(gray[0]-gray[1])<.0001&&std::abs(gray[1]-gray[2])<.0001&&gray[0]>.5&&gray[0]<.7,"HDR neutral remains neutral in SDR preview");
    std::vector<std::uint8_t> png;
    require(encode_png(image,png)&&png.size()>8&&!std::memcmp(png.data(),"\x89PNG\r\n\x1a\n",8),"Windows native PNG encoder");
    detail::Apartment apartment;IWICImagingFactory *factory_raw=nullptr;
    require(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_IWICImagingFactory,reinterpret_cast<void**>(&factory_raw))),"decoder factory");
    detail::Com<IWICImagingFactory> factory(factory_raw);IWICStream *stream_raw=nullptr;
    require(SUCCEEDED(factory->CreateStream(&stream_raw)),"decoder stream");detail::Com<IWICStream> stream(stream_raw);
    require(SUCCEEDED(stream->InitializeFromMemory(png.data(),DWORD(png.size()))),"PNG input stream");
    IWICBitmapDecoder *decoder_raw=nullptr;require(SUCCEEDED(factory->CreateDecoderFromStream(stream.get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder_raw)),"decode real PNG bytes");
    detail::Com<IWICBitmapDecoder> decoder(decoder_raw);IWICBitmapFrameDecode *frame_raw=nullptr;require(SUCCEEDED(decoder->GetFrame(0,&frame_raw)),"decoded frame");
    detail::Com<IWICBitmapFrameDecode> frame(frame_raw);UINT width=0,height=0;frame->GetSize(&width,&height);
    require(width==2&&height==2,"encoded PNG dimensions");
    IWICFormatConverter *convert_raw=nullptr;require(SUCCEEDED(factory->CreateFormatConverter(&convert_raw)),"decoder format converter");
    detail::Com<IWICFormatConverter> convert(convert_raw);
    require(SUCCEEDED(convert->Initialize(frame.get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)),"decode BGRA");
    std::array<BYTE,16> decoded{};require(SUCCEEDED(convert->CopyPixels(nullptr,8,16,decoded.data()))&&decoded==bgra,"real PNG roundtrip preserves all colors");
    const auto path=std::filesystem::current_path()/(L"native-thumbnail-\u00e9-"+std::to_wstring(GetCurrentProcessId())+L".png");
    require(!std::filesystem::exists(path)&&save_new(path,image),"Unicode PNG created at a new path");
    const auto size=std::filesystem::file_size(path);
    require(!save_new(path,image)&&std::filesystem::file_size(path)==size,"existing file cannot be overwritten");
    require(DeleteFileW(path.c_str()),"remove only this test's owned PNG");
    const auto replacement=std::filesystem::path(path.native()+L".replacement");
    require(!std::filesystem::exists(replacement),"isolated replacement test path");
    {
        PendingPng pending;require(pending.create(path,image),"PNG transaction owns a new file");
        require(!MoveFileExW(path.c_str(),replacement.c_str(),MOVEFILE_REPLACE_EXISTING),"owned PNG cannot be replaced before store commit");
        require(!pending.create(replacement,image)&&!std::filesystem::exists(replacement),"pending transaction cannot change its owned file");
        require(pending.rollback()&&!std::filesystem::exists(path),"failed store removes only its exact open PNG");
    }
    try {PendingPng pending;require(pending.create(path,image),"exception rollback fixture created");throw 1;}
    catch(int){}
    require(!std::filesystem::exists(path),"exception unwinding rolls back uncommitted PNG");
    {
        PendingPng pending;require(pending.create(path,image),"successful store fixture created");pending.commit();
    }
    require(std::filesystem::exists(path)&&std::filesystem::file_size(path)==size,"committed PNG survives transaction lifetime");
    {
        PendingPng collision;require(!collision.create(path,image),"existing PNG rejects new transaction");
    }
    require(std::filesystem::file_size(path)==size,"rejected transaction does not delete existing PNG");
    require(DeleteFileW(path.c_str()),"remove committed test PNG");
    std::puts("PASS: native capture/readback identity guards, thumbnail pixel/HDR/PNG roundtrip, Unicode create-only persistence and exact-handle rollback/exception lifetime.");
}
