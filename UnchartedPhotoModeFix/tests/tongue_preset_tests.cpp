#include "../src/tongue_preset.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
static unsigned checks=0;
static void require(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
int wmain(int argc,wchar_t **argv)
{
    tongue::Preset source{"Tongue \"five\" - mixed bend and twist",{{{12,5,-7},{-9,3,6},{16,-5,10},{-13,7,-6},{19,-8,11}}}},parsed;
    const auto encoded=tongue::encode(source);
    require(tongue::decode(encoded,parsed)&&parsed.name==source.name&&parsed.angles==source.angles,"source channels and quoted UTF-8 name round-trip exactly");
    auto legacy=encoded;legacy.replace(legacy.find("CONTROLS 2"),10,"CONTROLS 1");legacy.erase(legacy.find("EXTENSION_MM"));
    require(tongue::decode(legacy,parsed)&&parsed.extension_mm==0,"old presets retain zero extension");
    source.extension_mm=20;
    require(tongue::decode(tongue::encode(source),parsed)&&parsed.extension_mm==20,"extension saved and reloaded");
    require(tongue::duf(source).find("tongue01:?translation/z/value")!=std::string::npos,"extension has a Genesis 9 Mouth translation channel");
    require(!tongue::decode(encoded+"unknown\n",parsed),"unknown trailing data rejected");
    auto malformed=encoded;malformed.replace(0,7,"GENESIS8");require(!tongue::decode(malformed,parsed),"other rig rejected");
    malformed=encoded;const auto pos=malformed.find("tongue03");malformed.replace(pos,8,"tongue04");require(!tongue::decode(malformed,parsed),"duplicate/misordered bone rejected");
    if(argc==2)
    {
        const std::filesystem::path root=argv[1];
        require(!std::filesystem::exists(root),"verification output is create-only");
        std::filesystem::path saved;
        const auto result=tongue::save(root,source,saved);require(bool(result),"complete source and DUF published");
        tongue::file::Snapshot loaded;require(bool(tongue::file::read(saved/L"Controls.tongue",loaded))&&tongue::decode(loaded.bytes,parsed)&&parsed.angles==source.angles,"published game preset reloads exactly");
        require(std::filesystem::exists(saved/L"Tongue.duf"),"DUF present in the same published folder");
        std::ofstream path(root/L"published-path.txt");path<<saved.string();
        std::printf("Published tongue verification preset\n");
    }
    std::printf("Tongue preset: %u checks passed\n",checks);
}
