#include "../src/shader_capture.hpp"
#include <cassert>
#include <thread>
#include <iostream>

int main()
{
    using namespace shader_capture;
    using T=reshade::api::pipeline_subobject_type;
    std::array<std::uint8_t,64> code{};
    std::memcpy(code.data(),"DXBC",4);code[24]=64;
    reshade::api::shader_desc desc{code.data(),code.size()};
    reshade::api::pipeline_subobject part{T::pixel_shader,1,&desc};
    initialize(1,100,99,1,&part);
    assert(state.pipeline_count==1 && state.shader_count==1);
    assert(find(1,100)==1 && find(2,100)==0);
    initialize(1,100,99,1,&part); // ReShade may repeat an init notification.
    assert(state.pipeline_count==1 && state.shader_count==1);
    bind(1,100);assert(state.usage[0].bindings==0);
    performance_capture::state.deadline_ms=1;
    bind(1,100);assert(state.usage[0].bindings==1);
    retire(1,100);bind(1,100);assert(state.unknown_bindings==1);
    code[40]=4; // Deliberate digest collision; compare bytes before deduplication.
    initialize(1,100,99,1,&part);
    assert(state.pipeline_count==2 && state.shader_count==2 && find(1,100)==2);
    bind(1,100);assert(state.usage[1].bindings==1 && state.usage[0].bindings==1);
    auto writer=[](){for(int i=0;i<10000;++i)bind(1,100);};
    std::thread a(writer),b(writer);a.join();b.join();
    assert(state.usage[1].bindings==20001);
    desc.code_size=12;initialize(1,101,99,1,&part);
    assert(state.rejected_shaders==1 && state.pipelines[2].incomplete==1);
    // A rejected/unknown shader must not be silently attributed to the prior ID.
    assert(state.pipelines[2].shaders[4]==0);
    std::cout<<"Shader catalog: deduplication, collisions, handle reuse, dormant bindings, concurrent counters, malformed input passed\n";
}
