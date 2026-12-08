#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#define ImTextureID ImU64
#include "../third_party/imgui/imgui.h"
#include <reshade.hpp>
#include "../src/dlss5_controls.hpp"
#include "../src/shadow_telemetry.hpp"
#include <cstdio>
#include <cstdlib>

static dlss5_controls::Panel panel;
static unsigned frame=0,checks=0;
static void require(bool ok,const char *what) {
    ++checks;
    if(!ok){FILE *f=std::fopen("dlss5-fixture-failure.txt","w");std::fprintf(f,"frame %u: %s\n",frame,what);std::fclose(f);std::abort();}
}
static float readback(size_t index){return panel.readback().fields[index].value;}
static void tick(reshade::api::effect_runtime *runtime) {
    if(frame>=10)return;
    ++frame;panel.observe(runtime);
    require(panel.readback().active,"backend available through the real callback");
    auto module=GetModuleHandleW(L"UnchartedPhotoModeFix.addon64");
    auto state=reinterpret_cast<shadow_telemetry::State *>(GetProcAddress(module,"ChloeShadowTelemetry"));
    require(state && state->magic==0x3157444853484343,"versioned shadow export");
    bool expected=false,old=false;
    for(const auto &row:state->rows)if(row.active){expected|=row.width==(frame<=5?256u:512u);old|=frame>5 && row.width==256;}
    require(expected && !old,"actual D3D depth creation, destruction and replacement observed");
    if(frame==1) {
        require(readback(2)==0,"installed defaults are off before any frame");
        require(!dlss5_binary::backend_matches(GetModuleHandleW(L"UnchartedPhotoModeFix.addon64")),"unknown module hash rejected");
        require(panel.set_enabled(runtime,true) && readback(2)==1,"enable immediately acknowledged");
        require(panel.set_custom(runtime,0,.43f),"custom structure applied");
        require(panel.set_custom(runtime,13,2),"custom style applied");
        require(panel.set_custom(runtime,5,.88f),"custom intensity applied");
        require(!panel.set_custom(runtime,5,99),"out of range refused");
        require(!panel.set_custom(runtime,13,.5f),"fractional enum refused");
        require(!panel.set_custom(runtime,2,1),"custom cannot implicitly enable rendering");
    }
    if(frame==2) {
        for(int level=0;level<3;++level) {
            require(panel.select_level(runtime,level),"level applied live");
            require(std::abs(readback(5)-(level==0?.35f:level==1?.65f:1.f))<.0001f,"level verified from original callback");
        }
        require(panel.select_level(runtime,3),"restore saved Custom");
        require(std::abs(readback(0)-.43f)<.0001f && std::abs(readback(5)-.88f)<.0001f && readback(13)==2,"levels did not overwrite Custom");
    }
    if(frame==3) {
        require(panel.set_enabled(runtime,false) && readback(2)==0,"disable immediately acknowledged");
        dlss5_controls::Panel reopened;reopened.observe(runtime);
        require(reopened.select_level(runtime,0) && reopened.select_level(runtime,3),"saved Custom reloads in a new controller");
        require(std::abs(reopened.readback().fields[0].value-.43f)<.0001f && reopened.readback().fields[2].value==0,"restoring Custom does not enable NR");
    }
    // Exercise the shipping panel and its real ImGui ABI without foreground UI.
    ImGui::SetNextWindowPos(ImVec2(-30000,-30000));
    ImGui::Begin("##NRFixturePanel",nullptr,ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_NoSavedSettings);
    panel.draw(runtime);ImGui::End();
    if(frame==10) {
        FILE *f=std::fopen("dlss5-fixture-result.json","w");
        std::fprintf(f,"{\"frames\":10,\"checks\":%u,\"live_control\":\"passed\",\"depth_resources\":\"passed\",\"neural_evaluation\":\"not run\"}\n",checks);std::fclose(f);
    }
}
extern "C" __declspec(dllexport) const char *NAME="Photo Studio NR and shadows fixture";
BOOL WINAPI DllMain(HMODULE module,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) {
        if(!reshade::register_addon(module))return FALSE;
        reshade::register_event<reshade::addon_event::reshade_overlay>(&tick);
    }
    return TRUE;
}
