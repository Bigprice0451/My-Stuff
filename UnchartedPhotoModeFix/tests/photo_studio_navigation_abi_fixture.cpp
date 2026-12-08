// Actual ReShade function-table smoke test; loaded only by the hidden host.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>
#define ImTextureID ImU64
#include "../third_party/imgui/imgui.h"
#include <reshade.hpp>
#include "../src/photo_studio_navigation_ui.hpp"
static photo_studio_sections::Navigation navigation;
static photo_studio_sections::Menu menu;
static unsigned frames=0;
static void draw(reshade::api::effect_runtime *)
{
    if(frames>=10)return;
    ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({120,120});
    ImGui::Begin("Navigation ABI fixture",nullptr,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoDocking);
    menu.draw(navigation);
    photo_studio_sections::draw_tabs(navigation,[](auto section){ImGui::TextUnformatted(photo_studio_sections::label(section));});
    ImGui::End();navigation.next_frame();
    if(navigation.selected!=photo_studio_sections::Section::camera)ExitProcess(3);
    if(++frames==10)
    {
        auto file=std::fopen("navigation-abi-result.json","w");if(!file)ExitProcess(3);
        std::fprintf(file,"{\"frames\":10,\"navigation_abi\":\"passed\"}\n");std::fclose(file);
    }
}
extern "C" __declspec(dllexport) const char *NAME="Isolated Photo Studio navigation verification";
BOOL WINAPI DllMain(HMODULE module,DWORD reason,LPVOID)
{
    if(reason==DLL_PROCESS_ATTACH){DisableThreadLibraryCalls(module);if(!reshade::register_addon(module))return FALSE;
        reshade::register_event<reshade::addon_event::reshade_overlay>(&draw);}
    else if(reason==DLL_PROCESS_DETACH)reshade::unregister_addon(module);
    return TRUE;
}
