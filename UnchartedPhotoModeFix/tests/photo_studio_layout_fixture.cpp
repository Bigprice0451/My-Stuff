// Loaded only by the isolated hidden D3D12 host, never the installed game.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>
#include <cmath>
#define ImTextureID ImU64
#include "../third_party/imgui/imgui.h"
#include <reshade.hpp>
#include "../src/photo_studio_layout.hpp"

static unsigned checks=0,frames=0;
static void require(bool ok,const char *why)
{
    ++checks;
    if(!ok){std::FILE *file=std::fopen("layout-fixture-failure.txt","w");
        if(file){std::fprintf(file,"%s\n",why);std::fclose(file);}ExitProcess(2);}
}
static bool equal(ImVec2 a,ImVec2 b){return std::abs(a.x-b.x)<0.01f&&std::abs(a.y-b.y)<0.01f;}
static void draw(reshade::api::effect_runtime *)
{
    if(frames>=10)return;
    const auto display=ImGui::GetIO().DisplaySize;
    const ImVec2 positions[]={{20,20},{-80,20},{display.x-40,20},{20,-40},{20,display.y-40},
        {-80,-40},{display.x-40,display.y-40},{20,20},{20,20},{-80,display.y-40}};
    const ImVec2 size=frames<8?ImVec2{320,260}:ImVec2{450,330};
    ImGui::SetNextWindowPos(positions[frames]);ImGui::SetNextWindowSize(size);
    ImGui::Begin("Photo Studio layout fixture",nullptr,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoScrollbar);
    const auto before_position=reshade_imgui_abi::window_position();
    const auto before_size=reshade_imgui_abi::window_size();
    const auto before_content=reshade_imgui_abi::content_region_available();
    const float font_size=ImGui::GetFontSize();
    const auto observed=photo_studio_layout::observe();
    require(equal(observed.position,before_position)&&equal(observed.size,before_size),"observer records real geometry");
    require(equal(reshade_imgui_abi::window_position(),before_position),"edge position must not be rewritten mid-layout");
    require(equal(reshade_imgui_abi::window_size(),size),"edge drag and explicit resize retain chosen size");
    require(equal(reshade_imgui_abi::content_region_available(),before_content),"observer cannot change control layout");
    require(ImGui::GetFontSize()==font_size,"font scale is untouched");
    require(ImGui::GetIO().ConfigDockingWithShift,"docking requires deliberate Shift drag");
    ImGui::SetNextItemWidth(-1);const auto control_width=ImGui::CalcItemWidth();
    static float first_width=0;
    if(frames==0)first_width=control_width;
    require(frames<8?std::abs(control_width-first_width)<0.01f:control_width>first_width+100,"moving preserves control width; explicit resize can change it");
    ImGui::End();++frames;
    if(frames==10)
    {
        auto *file=std::fopen("layout-fixture-result.json","w");
        require(file!=nullptr,"fixture report writable");
        std::fprintf(file,"{\"frames\":%u,\"checks\":%u,\"actual_runtime\":\"ReShade 6.8.0\",\"geometry\":\"passed\"}\n",frames,checks);
        std::fclose(file);
    }
}
extern "C" __declspec(dllexport) const char *NAME="Isolated Photo Studio layout verification";
BOOL WINAPI DllMain(HMODULE module,DWORD reason,LPVOID)
{
    if(reason==DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(module);if(!reshade::register_addon(module))return FALSE;
        reshade::register_event<reshade::addon_event::reshade_overlay>(&draw);
    }
    else if(reason==DLL_PROCESS_DETACH)reshade::unregister_addon(module);
    return TRUE;
}
