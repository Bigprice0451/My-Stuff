// Headless, real ImGui input/layout at the exact production header revision.
// No OS input, game process, renderer or foreground window is used.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include "imgui.h"
#include "imgui_internal.h"
#include "../src/photo_studio_navigation_ui.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

using namespace photo_studio_sections;
static unsigned checks=0;
static void require(bool ok,const char *why)
{++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
static std::map<ImGuiID,ImRect> rectangles;
static std::map<ImGuiID,std::string> names;
static std::map<std::string,ImRect> items;
void ImGuiTestEngineHook_ItemAdd(ImGuiContext *,ImGuiID id,const ImRect &rect,const ImGuiLastItemData *)
{rectangles[id]=rect;if(names.count(id))items[names[id]]=rect;}
void ImGuiTestEngineHook_ItemInfo(ImGuiContext *ctx,ImGuiID id,const char *text,ImGuiItemStatusFlags)
{
    const bool popup=(ctx->CurrentWindow->Flags&ImGuiWindowFlags_Popup)!=0;
    names[id]=std::string(popup?"menu/":"main/")+text;
    if(rectangles.count(id))items[names[id]]=rectangles[id];
}
void ImGuiTestEngineHook_Log(ImGuiContext *,const char *,...){}
const char *ImGuiTestEngine_FindItemDebugLabel(ImGuiContext *,ImGuiID){return "fixture";}

static Navigation navigation;
static Menu menu;
static void frame(bool draw=true)
{
    items.clear();rectangles.clear();names.clear();
    ImGui::NewFrame();
    if(draw)
    {
        ImGui::SetNextWindowPos({20,20});ImGui::SetNextWindowSize({1500,650});
        ImGui::Begin("Photo Studio fixture",nullptr,ImGuiWindowFlags_NoSavedSettings);
        names[ImGui::GetID("##go_to_section")]="main/##go_to_section";
        menu.draw(navigation);
        draw_tabs(navigation,[](Section section){ImGui::Text("Content: %s",label(section));});
        ImGui::End();
    }
    ImGui::Render();navigation.next_frame();
}
static ImVec2 center(const std::string &name)
{require(items.count(name)!=0,name.c_str());return items.at(name).GetCenter();}
static void move(ImVec2 position){ImGui::GetIO().AddMousePosEvent(position.x,position.y);frame();frame();}
static void click(ImVec2 position)
{move(position);ImGui::GetIO().AddMouseButtonEvent(0,true);frame();ImGui::GetIO().AddMouseButtonEvent(0,false);frame();frame();}
static void open_menu()
{click(center("main/##go_to_section"));require(navigation.menu_open(),"dropdown opens");}
static void drag(const std::string &source,const std::string &target)
{
    const auto start=center(source),end=center(target);move(start);
    ImGui::GetIO().AddMouseButtonEvent(0,true);frame();frame();
    move({start.x+15,start.y});move(end);
    ImGui::GetIO().AddMouseButtonEvent(0,false);frame();frame();
}
static void tab_order(const Order &order)
{
    frame();frame();float last=-1;
    for(const auto section:order)
    {
        const auto position=center(std::string("main/")+label(section));
        require(position.x>last,"actual tab geometry follows committed order");last=position.x;
    }
}
int main()
{
    // Strict persistence validation and bounded insertion in both directions.
    require(parse(L"")==default_order,"missing setting defaults");
    require(parse(L"camera,camera,position,poses,pose_editor,expressions,photo_mode,image_quality")==default_order,"duplicate setting rejected");
    require(parse(L"camera,accessories,position,poses,pose_editor,expressions,photo_mode,unknown")==default_order,"unknown setting rejected");
    require(parse(serialize(default_order)+L",")==default_order,"extra setting rejected");
    Navigation core;core.open();core.move(Section::camera,Section::image_quality);
    require(core.order()==default_order&&core.draft().back()==Section::camera,"draft is isolated");
    core.move(Section::camera,Section::accessories);require(core.draft()==default_order,"upward insertion");
    core.move(Section::expressions,Section::camera);core.close();
    require(core.take_changed()&&!core.take_changed(),"changed order is saved once");
    require(parse(serialize(core.order()))==core.order(),"custom order round trip");
    core.open();core.reset();core.close();require(core.order()==default_order&&core.take_changed(),"reset commits and saves");
    core.open();core.close();require(!core.take_changed(),"unchanged menu needs no disk write");
    core.open();core.move(Section::camera,Section::position);core.observe_draw();core.next_frame();
    require(core.menu_open(),"normal render heartbeat keeps menu open");core.next_frame();
    require(!core.menu_open()&&core.take_changed(),"hidden window commits pending order");

    // Real Windows INI persistence, including a non-ASCII filename, in fixture cwd.
    const wchar_t *path=L".\\navigation-fixture-\u00e9.ini";
    const auto saved=serialize(core.order());
    require(WritePrivateProfileStringW(L"PhotoStudio",L"SectionOrder",saved.c_str(),path),"INI save");
    wchar_t value[256]{};GetPrivateProfileStringW(L"PhotoStudio",L"SectionOrder",L"",value,256,path);
    require(parse(value)==core.order(),"INI reload");require(DeleteFileW(path),"INI fixture cleanup");

    ImGui::CreateContext();auto &io=ImGui::GetIO();io.IniFilename=nullptr;
    io.DisplaySize={1600,900};io.DeltaTime=1.0f/60;io.ConfigInputTrickleEventQueue=false;
    unsigned char *pixels=nullptr;int width=0,height=0;io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    ImGui::GetCurrentContext()->TestEngineHookItems=true;
    frame();frame();require(navigation.selected==Section::camera,"Camera initially selected");tab_order(default_order);
    open_menu();drag("menu/Camera","menu/Expressions");
    require(navigation.menu_open(),"dragging does not select or close dropdown");
    require(navigation.order()==default_order&&navigation.draft()!=default_order,"drop changes only draft");
    const auto custom=navigation.draft();require(custom[5]==Section::camera,"dropped row inserted at destination");
    io.AddKeyEvent(ImGuiKey_Escape,true);frame();io.AddKeyEvent(ImGuiKey_Escape,false);frame();frame();
    require(!navigation.menu_open()&&navigation.order()==custom&&navigation.take_changed(),"Escape closes and applies order");
    require(navigation.selected==Section::camera,"reorder preserves selected identity");tab_order(custom);
    drag("main/Camera","main/Character");tab_order(custom);require(navigation.order()==custom,"tabs cannot reorder by dragging");
    open_menu();click(center("menu/Pose editor"));
    require(!navigation.menu_open()&&navigation.selected==Section::pose_editor,"ordinary dropdown click selects correct section");
    open_menu();click(center("menu/Reset to default order"));
    require(!navigation.menu_open()&&navigation.order()==default_order&&navigation.take_changed(),"reset row applies default and saves");
    require(navigation.selected==Section::pose_editor,"reset preserves selected section");tab_order(default_order);
    open_menu();drag("menu/Image quality","menu/Camera");
    const auto second=navigation.draft();click({1550,850});
    require(!navigation.menu_open()&&navigation.order()==second,"outside click applies reordered menu");tab_order(second);
    open_menu();drag("menu/Image quality","menu/Expressions");frame(false);frame(false);
    require(!navigation.menu_open()&&navigation.order()==navigation.draft(),"closing whole overlay applies reordered menu");
    ImGui::DestroyContext();
    std::printf("PASS: %u checks; real ImGui dropdown drag, click, Escape, outside close, hidden panel, fixed tabs, reset and Windows INI persistence.\n",checks);
}
