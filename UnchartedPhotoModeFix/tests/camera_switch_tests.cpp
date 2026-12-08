#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include "imgui.h"
#include "imgui_internal.h"
#include "../src/camera_switch_controls.hpp"
#include "../src/camera_switch_telemetry.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
static unsigned checks=0;
static void require(bool ok,const char *why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
struct Item {ImRect rect;bool checked=false,disabled=false;};
static std::map<ImGuiID,ImRect> rectangles;
static std::map<std::string,Item> items;
static ImGuiID combo_id=0;
void ImGuiTestEngineHook_ItemAdd(ImGuiContext *,ImGuiID id,const ImRect &rect,const ImGuiLastItemData *data){rectangles[id]=rect;if(id==combo_id)items["Return after"]={rect,false,(data->ItemFlags&ImGuiItemFlags_Disabled)!=0};}
void ImGuiTestEngineHook_ItemInfo(ImGuiContext *ctx,ImGuiID id,const char *label,ImGuiItemStatusFlags flags)
{items[label]={rectangles[id],(flags&ImGuiItemStatusFlags_Checked)!=0,(ctx->LastItemData.ItemFlags&ImGuiItemFlags_Disabled)!=0};}
void ImGuiTestEngineHook_Log(ImGuiContext *,const char *,...){}
const char *ImGuiTestEngine_FindItemDebugLabel(ImGuiContext *,ImGuiID){return "waist fixture";}
static camera_switch::Controls controls;
static double now=100;
static void frame()
{
    rectangles.clear();items.clear();ImGui::NewFrame();
    ImGui::SetNextWindowPos({20,20});ImGui::SetNextWindowSize({720,650});
    ImGui::Begin("Camera switch fixture",nullptr,ImGuiWindowFlags_NoSavedSettings);
    combo_id=ImGui::GetID("Return after");controls.draw(now,"");ImGui::End();ImGui::Render();
}
static void click(const char *label)
{
    require(items.count(label)!=0,"control exists");auto pos=items.at(label).rect.GetCenter();
    ImGui::GetIO().AddMousePosEvent(pos.x,pos.y);frame();frame();
    ImGui::GetIO().AddMouseButtonEvent(0,true);frame();
    ImGui::GetIO().AddMouseButtonEvent(0,false);frame();frame();
}
int main()
{
    using namespace camera_switch;
    for(int seconds:durations)for(int fps:{30,60,120,144})
    {
        Settings settings{'L',true,seconds};Toggle toggle;
        toggle.update(0,true,false,settings);toggle.update(.01,true,true,settings);
        require(toggle.standard()&&toggle.weight()==1,"press begins without snap");
        float previous=1;
        for(int frame=1;frame<=fps;++frame)
        {
            toggle.update(.01+double(frame)/fps,true,true,settings);
            require(toggle.standard(),"holding key cannot repeat");
            require(toggle.weight()<=previous&&previous-toggle.weight()<.09f,"smooth monotonic transition");
            previous=toggle.weight();
        }
        require(toggle.weight()==0,"standard endpoint");
        toggle.update(seconds+.009,true,true,settings);require(toggle.standard(),"timer not early");
        toggle.update(seconds+.011,true,true,settings);require(!toggle.standard()&&toggle.weight()==0,"timer starts smooth return");
        toggle.update(seconds+1,true,true,settings);require(toggle.weight()==1,"timed return exact endpoint");
    }
    Settings settings{'L',false,10};Toggle toggle;
    toggle.update(0,true,true,settings);require(!toggle.standard(),"held key on startup ignored");
    toggle.update(1,true,false,settings);toggle.update(2,true,true,settings);toggle.update(2.4,true,false,settings);
    const float before=toggle.weight();toggle.update(2.4,true,true,settings);
    require(!toggle.standard()&&toggle.weight()==before,"rapid reversal starts at current view");
    toggle.update(3.1,true,false,settings);require(toggle.weight()==1,"early return finishes");
    toggle.update(4,false,true,settings);toggle.update(5,true,true,settings);
    require(!toggle.standard(),"focus/overlay held input cannot trigger");
    toggle.update(6,true,false,settings);toggle.update(7,true,true,settings);toggle.update(100,true,false,settings);
    require(toggle.standard()&&toggle.weight()==0,"manual mode has no timeout");
    const float old=toggle.weight();toggle.update(NAN,true,true,settings);require(toggle.weight()==old,"invalid time ignored");
    Toggle spam;unsigned routed=0;
    spam.update(0,true,false,settings);
    for(int i=1;i<35;++i)spam.update(i*.01,true,i%2,settings,[&]{++routed;return true;});
    require(routed==1&&!spam.standard(),"rapid presses do not stack timers or toggle the fallback");
    spam.update(.40,true,false,settings);spam.update(.41,true,true,settings,[&]{++routed;return true;});
    require(routed==2,"fresh press after debounce works");
    for(int fps:{30,60,120,144})
    {
        CutsceneHold hold;hold.update(0,true,true,false);hold.update(.1,true,true,true);
        for(int frame=1;frame<fps*1.7;++frame){hold.update(.1+double(frame)/fps,true,true,true);require(hold.weight()==0,"cutscene requires full 1.7 second hold");}
        hold.update(1.8,true,true,true);require(hold.weight()<.00001f,"hold starts without a snap");
        hold.update(2.1,true,true,true);require(hold.weight()==1,"cutscene follow reaches full lock");
        hold.update(2.2,true,true,false);require(hold.weight()==0,"release immediately restores authored camera");
        hold.update(3,true,false,true);hold.update(5,true,true,true);
        require(hold.weight()==0,"held exploration press cannot carry into cutscene");
        hold.update(6,true,true,false);hold.update(7,true,true,true);hold.update(9,true,true,true);
        require(hold.weight()==1,"fresh cutscene hold accepted");
        hold.update(9.1,false,true,true);require(hold.weight()==0,"focus loss releases cutscene view");
        hold.update(12,true,true,true);require(hold.weight()==0,"focus recovery cannot replay held key");
    }
    BindingCapture capture;
    for(int key:std::array<int,8>{'L','X',VK_F12,VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2})
    {
        capture.begin();require(!capture.poll(true,[](int k){return k==VK_LBUTTON;}),"arming click ignored");
        require(!capture.poll(true,[](int){return false;}),"release arms capture");
        require(capture.poll(true,[&](int k){return k==key;})==key&&!capture.active(),"keyboard/mouse binding");
    }
    capture.begin();capture.poll(false,[](int){return false;});require(!capture.active(),"focus loss cancels binding");
    require(known_binding(VK_F6)&&known_binding(VK_RBUTTON)&&!known_binding('L'),"known conflicts warn without rejecting");
    require(duration(9)==10&&duration(15)==15&&!valid_key(999),"invalid preferences fall back");
    wchar_t folder[MAX_PATH]{};GetTempPathW(MAX_PATH,folder);
    const auto ini=std::wstring(folder)+L"chloe-switch-test-"+std::to_wstring(GetCurrentProcessId())+L".ini";
    require(GetFileAttributesW(ini.c_str())==INVALID_FILE_ATTRIBUTES,"fresh fixture INI");
    controls.load(ini.c_str());require(controls.settings.key=='L'&&controls.settings.timed&&controls.settings.seconds==10,"new defaults");
    ImGui::CreateContext();auto &io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={900,800};io.DeltaTime=1.f/60;io.ConfigInputTrickleEventQueue=false;
    unsigned char *pixels;int w,h;io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    ImGui::GetCurrentContext()->TestEngineHookItems=true;frame();frame();
    require(!items.at("Return after").disabled,"timer choices enabled by default");
    click("Automatically return to the modded camera");require(!controls.settings.timed,"timer can be disabled");
    Controls disabled;disabled.load(ini.c_str());require(!disabled.settings.timed,"saved opt-out survives restart");
    require(items.at("Return after").disabled,"timer choices disabled by checkbox");
    click("Automatically return to the modded camera");require(controls.settings.timed,"timer checkbox works");
    require(!items.at("Return after").disabled,"timer choices enabled");
    click("Return after");click("30 seconds");require(controls.settings.seconds==30,"30 second dropdown works");
    const auto label="Binding: "+key_name('L')+"##camera_switch_bind";
    click(label.c_str());require(controls.capture.active(),"binding button arms capture");
    controls.tick(now,true,true,false,[](int){return false;});
    controls.tick(now+.01,true,true,false,[](int k){return k==VK_XBUTTON2;});
    require(controls.settings.key==VK_XBUTTON2&&!controls.capture.active()&&!controls.toggle.standard(),"mouse bind accepted without activation");
    Controls restored;restored.load(ini.c_str());
    require(restored.settings.key==VK_XBUTTON2&&restored.settings.timed&&restored.settings.seconds==30,"binding/timer survive restart");
    frame();click("Reset to L");require(controls.settings.key=='L',"reset binding");
    restored.load(ini.c_str());require(restored.settings.key=='L',"reset persisted");
    for(bool photo:{false,true})
    {
        controls.tick(now,true,false,photo,[](int){return false;});
        controls.tick(now+.01,true,false,photo,[](int k){return k=='L';});
        require(controls.toggle.standard(),"Photo Mode cannot toggle camera");
    }
    publish(controls.settings,controls.toggle,now+.02);
    require(ChloeCameraSwitchTelemetry.sequence.load()%2==0&&ChloeCameraSwitchTelemetry.key.load()=='L',"stable recorder export");
    WritePrivateProfileStringW(L"CameraSwitch",L"Key",L"999",ini.c_str());
    WritePrivateProfileStringW(L"CameraSwitch",L"ReturnSeconds",L"999",ini.c_str());
    restored.load(ini.c_str());require(restored.settings.key=='L'&&restored.settings.seconds==10,"malformed INI restored safely");
    require(DeleteFileW(ini.c_str()),"fixture cleaned");ImGui::DestroyContext();
    std::printf("PASS: %u camera switch timing, input, actual UI and persistence checks.\n",checks);
}

