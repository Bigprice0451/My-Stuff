#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define ImTextureID ImU64
#include "../third_party/imgui/imgui.h"
#include <reshade.hpp>
#include "../src/reshade_imgui_abi.hpp"

static void require(bool condition,const char *message)
{ if(!condition){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);} }

int wmain(int argc,wchar_t **argv)
{
    require(argc==2,"MSVC fixture DLL path required");
    const auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    require(module!=nullptr,"load separately MSVC-targeted fixture");
    auto position=reinterpret_cast<ImVec2(*)()>(GetProcAddress(module,"fixture_position"));
    auto size=reinterpret_cast<ImVec2(*)()>(GetProcAddress(module,"fixture_size"));
    auto set=reinterpret_cast<void(*)(float,float)>(GetProcAddress(module,"fixture_set"));
    require(position&&size&&set,"fixture exports available");
    imgui_function_table table{};
    table.GetWindowPos=position;table.GetWindowSize=size;table.GetContentRegionAvail=position;
    imgui_function_table_instance()=&table;
    auto available=reshade_imgui_abi::content_region_available();
    require(available.x==-123.5f&&available.y==456.25f,"tongue content width uses actual MSVC return convention");
    auto value=reshade_imgui_abi::vector_result(position);
    require(value.x==-123.5f&&value.y==456.25f,"MSVC hidden-output return reaches MinGW value");
    value=reshade_imgui_abi::vector_result(size);
    require(value.x==1920&&value.y==1080,"second vector function remains independent");
    for(int i=0;i<10000;++i)
    {
        const float x=static_cast<float>(i)*.25f-1200,y=static_cast<float>(i)*-.125f+300;
        set(x,y);value=reshade_imgui_abi::vector_result(position);
        require(std::memcmp(&x,&value.x,4)==0&&std::memcmp(&y,&value.y,4)==0,"repeated by-value results preserve exact components");
    }
    FreeLibrary(module);
    std::puts("PASS: LLVM-MinGW caller / separately MSVC-targeted ImVec2 return ABI, both editor vector calls and 10000 changing results.");
}
