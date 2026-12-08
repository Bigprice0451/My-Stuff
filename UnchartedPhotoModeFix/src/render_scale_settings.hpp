#pragma once
#include <Windows.h>
#include "render_scale.hpp"
namespace render_scale {
struct Choice {int preset=0,custom=100;};
inline Choice load(const wchar_t *path) {
    return {std::clamp(static_cast<int>(GetPrivateProfileIntW(L"ImageQuality",L"RenderScalePreset",0,path)),0,4),
            clamp_percent(static_cast<int>(GetPrivateProfileIntW(L"ImageQuality",L"CustomRenderPercent",100,path)))};
}
inline bool save(const wchar_t *path,Choice choice) {
    wchar_t text[16]{};
    _snwprintf_s(text,_countof(text),_TRUNCATE,L"%d",std::clamp(choice.preset,0,4));
    bool saved=WritePrivateProfileStringW(L"ImageQuality",L"RenderScalePreset",text,path)!=FALSE;
    _snwprintf_s(text,_countof(text),_TRUNCATE,L"%d",clamp_percent(choice.custom));
    return WritePrivateProfileStringW(L"ImageQuality",L"CustomRenderPercent",text,path)!=FALSE && saved;
}
}
