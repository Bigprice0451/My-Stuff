#include "../src/shadow_cascade_blend.hpp"
extern "C" {
volatile LONG native_shadow_resolution_enabled=1;
__declspec(dllexport) void SetBlendEnabled(int enabled){InterlockedExchange(&native_shadow_resolution_enabled,enabled?1:0);}
__declspec(dllexport) std::uint64_t BlendBindings(){return shadow_cascade_blend::bindings.load();}
__declspec(dllexport) unsigned BlendLive(){return shadow_cascade_blend::live_resolve.load()+shadow_cascade_blend::live_prepass.load();}
__declspec(dllexport) std::uint64_t BlendFailures(){return shadow_cascade_blend::failures.load();}
__declspec(dllexport) int IdentifyShader(const void *code,std::size_t size){reshade::api::shader_desc desc{code,size};return shadow_cascade_blend::identify(desc);}
}
BOOL WINAPI DllMain(HMODULE module,DWORD reason,LPVOID){
    using namespace shadow_cascade_blend;
    if(reason==DLL_PROCESS_ATTACH){
        if(!reshade::register_addon(module))return FALSE;
        // Only this isolated fixture bypasses the production executable gate.
        reshade::register_event<reshade::addon_event::init_device>(&initialize_device);
        reshade::register_event<reshade::addon_event::destroy_device>(&on_destroy_device);
        reshade::register_event<reshade::addon_event::init_pipeline>(&on_init);
        reshade::register_event<reshade::addon_event::destroy_pipeline>(&on_destroy);
        reshade::register_event<reshade::addon_event::bind_pipeline>(&on_bind);
    }else if(reason==DLL_PROCESS_DETACH)reshade::unregister_addon(module);
    return TRUE;
}
