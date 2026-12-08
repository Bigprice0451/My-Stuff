#include "../src/upscaler_policy.hpp"
#include <cstdlib>
#include <iostream>

namespace
{
void require(bool value,const char *message)
{
    if(!value){std::cerr<<"FAIL: "<<message<<'\n';std::exit(1);}
}
}

int main()
{
    using upscaler_policy::Selection;
    require(upscaler_policy::detect(0x10DE)==Selection::nvidia_dlaa,"NVIDIA selects DLAA");
    require(upscaler_policy::detect(0x1002)==Selection::amd_fsr_native,"AMD selects FSR Native AA");
    require(upscaler_policy::detect(0x8086)==Selection::automatic,"unrequested vendors remain undecided");
    require(upscaler_policy::effective(Selection::automatic,Selection::amd_fsr_native)==Selection::amd_fsr_native,
        "automatic uses the saved detection");
    require(upscaler_policy::effective(Selection::nvidia_dlaa,Selection::amd_fsr_native)==Selection::nvidia_dlaa,
        "manual NVIDIA override wins");
    require(upscaler_policy::effective(Selection::amd_fsr_native,Selection::nvidia_dlaa)==Selection::amd_fsr_native,
        "manual AMD override wins");
    require(upscaler_policy::effective(Selection::amd_fsr31_native,Selection::amd_fsr_native)==Selection::amd_fsr31_native,
        "manual FSR 3.1 fallback wins");
    std::cout<<"upscaler policy tests passed\n";
}
