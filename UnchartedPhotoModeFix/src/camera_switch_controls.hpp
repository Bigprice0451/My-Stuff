#pragma once
#include <Windows.h>
#include <string>
#include "camera_switch.hpp"

namespace camera_switch
{
inline std::string key_name(int key)
{
    switch(key)
    {
    case VK_LBUTTON:return "Mouse left";case VK_RBUTTON:return "Mouse right";
    case VK_MBUTTON:return "Mouse middle";case VK_XBUTTON1:return "Mouse 4 (back)";
    case VK_XBUTTON2:return "Mouse 5 (forward)";
    }
    char name[96]{};UINT scan=MapVirtualKeyW(key,MAPVK_VK_TO_VSC);
    if(key==VK_LEFT||key==VK_RIGHT||key==VK_UP||key==VK_DOWN||key==VK_PRIOR||key==VK_NEXT||
       key==VK_END||key==VK_HOME||key==VK_INSERT||key==VK_DELETE||key==VK_DIVIDE||key==VK_NUMLOCK)scan|=0x100;
    if(GetKeyNameTextA(static_cast<LONG>(scan<<16),name,sizeof(name)))return name;
    return "Key "+std::to_string(key);
}
inline const char *known_binding(int key)
{
    switch(key)
    {
    case VK_F6:return "Enter Photo Mode";case VK_F7:return "Photo Mode antialiasing";
    case VK_SPACE:return "Play/pause or cutscene Photo Mode shortcut";case 'H':return "Photo Mode settings and expressions";
    case VK_TAB:return "Photo Mode playback controls";case 'Z':return "Pose editor Undo (with Ctrl)";
    case 'W':case 'A':case 'S':case 'D':case 'Q':case 'E':return "Camera movement";
    case VK_SHIFT:case VK_LSHIFT:case VK_RSHIFT:return "Camera speed / docking";
    case VK_RBUTTON:return "Camera look / game aiming";
    case VK_LBUTTON:return "Menu selection / game action";
    default:return nullptr;
    }
}

class Controls
{
    std::wstring path_;
    bool save_failed_=false;
    void save()
    {
        const auto key=std::to_wstring(settings.key),seconds=std::to_wstring(settings.seconds);
        const bool a=WritePrivateProfileStringW(L"CameraSwitch",L"Key",key.c_str(),path_.c_str())!=FALSE;
        const bool b=WritePrivateProfileStringW(L"CameraSwitch",L"TimedReturn",settings.timed?L"1":L"0",path_.c_str())!=FALSE;
        const bool c=WritePrivateProfileStringW(L"CameraSwitch",L"ReturnSeconds",seconds.c_str(),path_.c_str())!=FALSE;
        save_failed_=!a||!b||!c;
    }
public:
    Settings settings{};
    Toggle toggle{};
    CutsceneHold cutscene{};
    BindingCapture capture{};
    void load(const wchar_t *path)
    {
        path_=path;
        const int key=static_cast<int>(GetPrivateProfileIntW(L"CameraSwitch",L"Key",'L',path));
        settings.key=valid_key(key)?key:'L';
        settings.timed=GetPrivateProfileIntW(L"CameraSwitch",L"TimedReturn",Settings{}.timed?1:0,path)!=0;
        settings.seconds=duration(static_cast<int>(GetPrivateProfileIntW(L"CameraSwitch",L"ReturnSeconds",10,path)));
    }
    template<class Down> void tick(double now,bool foreground,bool overlay,bool photo,Down down)
    {tick(now,foreground,overlay,photo,down,[]{return false;});}
    template<class Down,class Route> void tick(double now,bool foreground,bool overlay,bool photo,Down down,Route route,bool cinematic=false)
    {
        const bool was_capturing=capture.active();
        if(const int key=capture.poll(foreground&&overlay,down))
        {settings.key=key;save();toggle.suppress();}
        const bool allowed=foreground&&!overlay&&!photo&&!was_capturing;
        cutscene.update(now,allowed,cinematic,down(settings.key));
        toggle.update(now,allowed&&!cinematic,down(settings.key),settings,route);
    }
    // Conflict text is supplied from the host's current ReShade configuration.
    // Game bindings are not exposed by its public API, so never claim completeness.
    void draw(double now,const std::string &reshade_conflict)
    {
        ImGui::TextUnformatted("Standard / modded camera shortcut");
        ImGui::Text("Current view: %s",toggle.standard()?"Standard":"Modded (your saved choices)");
        const auto label="Binding: "+key_name(settings.key)+"##camera_switch_bind";
        if(ImGui::Button(label.c_str())){capture.begin();toggle.suppress();}
        ImGui::SameLine();
        if(ImGui::Button("Reset to L")){settings.key='L';capture.cancel();toggle.suppress();save();}
        if(capture.active())
        {
            ImGui::TextWrapped("Release the current buttons, then press a key or mouse button.");
            if(ImGui::Button("Cancel binding"))capture.cancel();
        }
        if(const auto *conflict=known_binding(settings.key))ImGui::TextWrapped("Warning: this button is also used for %s. You can keep this binding.",conflict);
        if(!reshade_conflict.empty())ImGui::TextWrapped("Warning: this button is also assigned to %s. You can keep this binding.",reshade_conflict.c_str());
        ImGui::TextWrapped("Press once for the standard gameplay camera; press again to return smoothly. Keyboard and five mouse buttons are supported. Extra mouse buttons can use a keyboard assignment from your mouse software. Other game or external bindings may also share this button.");
        if(ImGui::Checkbox("Automatically return to the modded camera",&settings.timed))save();
        ImGui::BeginDisabled(!settings.timed);
        int selected=settings.seconds==15?1:settings.seconds==30?2:0;
        if(ImGui::Combo("Return after",&selected,"10 seconds\0" "15 seconds\0" "30 seconds\0"))
        {settings.seconds=durations[selected];save();}
        ImGui::EndDisabled();
        if(toggle.standard()&&settings.timed&&toggle.remaining(now)>0)ImGui::Text("Returning in %.1f seconds",toggle.remaining(now));
        ImGui::TextWrapped("In standard exploration/gameplay, the same button smoothly moves into a low rear three-quarter close view, holds for 7 seconds, then returns. Press again to return early. A ledge grab, aiming, interaction, cutscene or Photo Mode cancels this temporary view immediately so its camera can take over. Quick repeat presses are ignored; timers never stack.");
        ImGui::TextWrapped("During a cutscene, hold the binding for 1.7 seconds for a low rear three-quarter camera locked to Chloe's animated hips. It moves and rotates with her hips to stay behind her when she turns. Keep holding to follow her; release to restore the original shot. Cutscene playback and audio continue throughout. Unavailable Chloe tracking keeps the authored camera.");
        ImGui::TextWrapped("The shortcut is inactive while typing in ReShade or using Photo Mode. Press it again to return early. The binding and timer choice save automatically. The 10/15/30-second timer applies only to the standard/modded camera toggle.");
        if(save_failed_)
        {
            ImGui::TextWrapped("Could not save these choices. They still apply for this session.");
            if(ImGui::Button("Retry saving camera shortcut"))save();
        }
        ImGui::Separator();
    }
};
}
