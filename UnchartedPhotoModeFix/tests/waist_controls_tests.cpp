#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include "imgui.h"
#include "imgui_internal.h"
#include "../../UnchartedChloeGear/src/waist_controls.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
static unsigned checks=0;
static void require(bool ok,const char *why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
struct Item {ImRect rect;bool checked=false,disabled=false;};
static std::map<ImGuiID,ImRect> rectangles;
static std::map<std::string,Item> items;
void ImGuiTestEngineHook_ItemAdd(ImGuiContext *,ImGuiID id,const ImRect &rect,const ImGuiLastItemData *){rectangles[id]=rect;}
void ImGuiTestEngineHook_ItemInfo(ImGuiContext *ctx,ImGuiID id,const char *label,ImGuiItemStatusFlags flags)
{items[label]={rectangles[id],(flags&ImGuiItemStatusFlags_Checked)!=0,(ctx->LastItemData.ItemFlags&ImGuiItemFlags_Disabled)!=0};}
void ImGuiTestEngineHook_Log(ImGuiContext *,const char *,...){}
const char *ImGuiTestEngine_FindItemDebugLabel(ImGuiContext *,ImGuiID){return "waist fixture";}
static bool master=false,save_failed=false,fail_writes=false;
static waist_accessories::Mask selected=0;
static constexpr auto ini=L".\\waist-controls-fixture.ini";
static bool save(const wchar_t *key,bool value){return !fail_writes&&WritePrivateProfileStringW(L"Gear",key,value?L"1":L"0",ini);}
static void frame()
{
    rectangles.clear();items.clear();ImGui::NewFrame();
    ImGui::SetNextWindowPos({20,20});ImGui::SetNextWindowSize({550,500});
    ImGui::Begin("Waist controls fixture",nullptr,ImGuiWindowFlags_NoSavedSettings);
    chloe_gear::draw_waist_controls([]{return master;},[]{return selected;},
        [](bool value){if(!save(L"HideWaistAccessories",value))return false;master=value;return true;},
        [](const auto &item,bool value){if(!save(item.key,value))return false;
            selected=value?selected|item.bit:selected&~item.bit;return true;},save_failed);
    ImGui::End();ImGui::Render();
}
static void click(const char *label)
{
    require(items.count(label)!=0,"control exists");auto pos=items.at(label).rect.GetCenter();
    ImGui::GetIO().AddMousePosEvent(pos.x,pos.y);frame();frame();
    ImGui::GetIO().AddMouseButtonEvent(0,true);frame();
    ImGui::GetIO().AddMouseButtonEvent(0,false);frame();frame();
}
static void check_children()
{
    for(const auto &item:waist_accessories::items)
    {
        require(items.at(item.label).checked==(master||bool(selected&item.bit)),"effective checkmark");
        require(items.at(item.label).disabled==master,"master greys children only while on");
    }
}
int main()
{
    ImGui::CreateContext();auto &io=ImGui::GetIO();io.IniFilename=nullptr;
    io.DisplaySize={800,700};io.DeltaTime=1.0f/60;io.ConfigInputTrickleEventQueue=false;
    unsigned char *pixels;int w,h;io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    ImGui::GetCurrentContext()->TestEngineHookItems=true;frame();frame();check_children();
    for(const auto &item:waist_accessories::items)
    {click(item.label);require(selected==item.bit,"one accessory toggles independently");check_children();click(item.label);require(selected==0,"individual restore");}
    click("Hide pouch");click("Hide flashlight");const auto previous=selected;
    click("Hide waist accessories");require(master,"master switched on");check_children();
    for(const auto &item:waist_accessories::items){click(item.label);require(master&&selected==previous,"disabled child cannot overwrite saved choice");}
    master=false;selected=0;
    master=GetPrivateProfileIntW(L"Gear",L"HideWaistAccessories",0,ini)!=0;
    for(const auto &item:waist_accessories::items)if(GetPrivateProfileIntW(L"Gear",item.key,0,ini))selected|=item.bit;
    require(master&&selected==previous,"master and individual choices survive reload");frame();check_children();
    click("Hide waist accessories");require(!master&&selected==previous,"master off restores individual choices");check_children();
    fail_writes=true;click("Hide waist accessories");require(!master&&save_failed,"failed master save keeps native state");check_children();
    click("Hide piton");require(selected==previous&&save_failed,"failed individual save keeps native state");check_children();
    require(DeleteFileW(ini),"fixture settings cleaned");ImGui::DestroyContext();
    std::printf("PASS: %u actual checkbox, master override, disabled-child, persistence and failed-save checks.\n",checks);
}
