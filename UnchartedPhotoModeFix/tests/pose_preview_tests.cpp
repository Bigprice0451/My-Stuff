#include "../src/pose_preview.hpp"
#include "../src/pose_preview_catalog.generated.hpp"
#include "../src/pose_editor_rig.generated.hpp"
#include "../src/expression_preview_catalog.generated.hpp"
#include "../src/expression_pose_library.generated.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>

static unsigned checks=0;
#define CHECK(test) do{++checks;if(!(test)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#test);std::exit(1);}}while(false)
struct Gpu
{
    unsigned uploads=0,waits=0,destroys=0;bool fail=false;std::set<std::uint64_t> owned;
    pose_preview::Backend backend()
    {
        return {this,[](void *p,const photo_thumbnail::Image &image,pose_preview::Texture &out)
        {
            auto &g=*static_cast<Gpu *>(p);CHECK(image.width<=320&&image.height<=320);
            if(g.fail)return false;
            out={++g.uploads,std::uint64_t(g.uploads+100)};g.owned.insert(out.resource);return true;
        },[](void *p){++static_cast<Gpu *>(p)->waits;},[](void *p,pose_preview::Texture t)
        {auto &g=*static_cast<Gpu *>(p);CHECK(g.waits>0);CHECK(g.owned.erase(t.resource)==1);++g.destroys;}};
    }
};

int wmain(int argc,wchar_t **argv)
{
    using namespace pose_preview;
    CHECK(catalog::entries.size()==pose_editor::rig::source_ids.size());
    for(std::size_t i=0;i<catalog::entries.size();++i)
    {CHECK(catalog::entries[i].id==pose_editor::rig::source_ids[i]);CHECK(*catalog::entries[i].original_name);CHECK(*catalog::entries[i].file);}
    CHECK(expressions::entries.size()==std::size(expression_pose::library::entries));
    for(std::size_t i=0;i<expressions::entries.size();++i)
    {CHECK(std::string_view(expressions::entries[i].label)==expression_pose::library::entries[i].label);CHECK(*expressions::entries[i].file);}
    CHECK(matches("Standing Essentials / Pose 01","standing"));CHECK(matches("Pose 01",""));CHECK(!matches("Pose 01","Pose 02"));
    const auto folder=std::filesystem::temp_directory_path()/(L"ChloePreviewTest-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(std::filesystem::create_directory(folder));
    photo_thumbnail::Image source{512,256,std::vector<std::uint8_t>(512*256*4,255)},decoded;
    std::vector<std::uint8_t> bytes;CHECK(photo_thumbnail::encode_png(source,bytes));
    for(unsigned i=0;i<20;++i)
    {std::ofstream file(folder/(std::to_wstring(i)+L".png"),std::ios::binary);file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());CHECK(bool(file));}
    CHECK(decode(folder/L"0.png",decoded));CHECK(decoded.width==320&&decoded.height==160);
    CHECK(decoded.bgra.size()==320*160*4);CHECK(decoded.bgra[0]==255);
    CHECK(!decode(folder/L"absent.png",decoded));
    {std::ofstream bad(folder/L"bad.png");bad<<"not a png file but longer than twenty four bytes";}
    CHECK(!decode(folder/L"bad.png",decoded));
    Gpu gpu,foreign;Cache cache;CHECK(cache.bind(gpu.backend()));CHECK(!cache.bind(foreign.backend()));
    for(unsigned i=0;i<Cache::capacity;++i)CHECK(cache.get(folder/(std::to_wstring(i)+L".png")));
    CHECK(gpu.uploads==Cache::capacity&&gpu.waits==0);
    CHECK(cache.get(folder/L"0.png"));CHECK(gpu.uploads==Cache::capacity&&gpu.waits==0);
    CHECK(cache.get(folder/L"16.png"));CHECK(gpu.waits==1&&gpu.destroys==1&&gpu.owned.size()==Cache::capacity);
    CHECK(!cache.get(folder/L"bad.png"));const auto wait_count=gpu.waits;
    CHECK(!cache.get(folder/L"bad.png")&&gpu.waits==wait_count);
    cache.clear(&foreign);CHECK(!gpu.owned.empty());
    cache.clear(&gpu);CHECK(gpu.owned.empty()&&gpu.uploads==gpu.destroys);
    CHECK(cache.bind(gpu.backend()));gpu.fail=true;CHECK(!cache.get(folder/L"17.png"));cache.clear(&gpu);
    if(argc>=2)
    {
        const std::filesystem::path bundle=argv[1];
        for(const auto &entry:catalog::entries)CHECK(decode(bundle/entry.file,decoded));
    }
    if(argc>=3)
    {
        const std::filesystem::path root=argv[2];
        for(const auto &entry:expressions::entries)
            CHECK(decode(root/L"expression"/entry.file,decoded)||
                  decode(root/L"expressions"/entry.file,decoded)||
                  decode(root/entry.file,decoded));
    }
    // Only remove the private directory created above; a pre-existing path fails
    // before any test files are opened. No source bundle is ever modified.
    CHECK(std::filesystem::remove_all(folder)>0);
    std::printf("Pose previews: %u checks passed (PNG decoding, catalog identity, bounded cache and resource ownership).\n",checks);
}
