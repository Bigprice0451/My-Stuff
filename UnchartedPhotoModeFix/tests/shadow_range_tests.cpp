#include "../src/native_shadow_range.hpp"
#include "shadow_range_constants.generated.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
extern "C" {volatile LONG native_shadow_resolution_enabled=0;}
unsigned checks=0;
void require(bool result,const char *message){++checks;if(!result)throw std::runtime_error(message);}
int main(int argc,char **)try {
    constexpr std::size_t size=0x2aa0000;
    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    require(base!=0,"private image");
    std::memcpy(reinterpret_cast<void *>(base+native_shadow_range::binary::builder_rva),native_shadow_range::binary::builder,sizeof(native_shadow_range::binary::builder));fill_shadow_constants(base);
    if(argc>1){*reinterpret_cast<unsigned char *>(base+native_shadow_range::binary::builder_rva+250)^=1;
        require(!native_shadow_range::install(base,true),"any changed native builder byte rejected");return 0;}
    auto builder=reinterpret_cast<native_shadow_range::Builder>(base+native_shadow_range::binary::builder_rva);
    std::array<char,0x500> properties{},camera{},owner{},scene{};
    *reinterpret_cast<void **>(scene.data()+0x18)=owner.data();*reinterpret_cast<void **>(scene.data()+8)=properties.data();
    *reinterpret_cast<void **>(owner.data()+0x28)=camera.data();*reinterpret_cast<float *>(camera.data()+0x39c)=0.1f;
    *reinterpret_cast<float *>(properties.data()+0x54)=80.f;
    *reinterpret_cast<unsigned *>(properties.data()+0x1e8)=4;
    std::uint64_t count=99;std::array<float,9> native{},actual{};
    builder(nullptr,scene.data(),&count,native.data());require(count==4,"real native builder count");
    require(native[1]==10 && native[2]==20 && native[3]==45 && native[4]==80,"real native automatic split distances");
    require(!native_shadow_range::install(base,false),"unverified executable blocked");
    require(native_shadow_range::install(base,true),"guarded real MinHook installation");
    for(bool enabled:{false,true,false,true}) {
        native_shadow_resolution_enabled=enabled;builder(nullptr,scene.data(),&count,actual.data());
        require(actual[0]==native[0]&&actual[4]==native[4]&&count==4,"native near far count unchanged");
        for(unsigned i=1;i<4;++i)require(actual[i]==(enabled?native[i]*1.25f:native[i]),"range enabled and fully restored off");
        for(unsigned i=5;i<9;++i)require(actual[i]==native[i],"native unused far slots unchanged");
    }
    // Scene-authored splits use the same policy, without persistent scene edits.
    *reinterpret_cast<unsigned *>(properties.data()+0x1ec)=1;
    const float authored[]={4,5,12,-80};std::memcpy(properties.data()+0x1f0,authored,sizeof(authored));
    builder(nullptr,scene.data(),&count,actual.data());require(actual[1]==4.5f&&actual[2]==6.25f&&actual[3]==15&&actual[4]==80,"authored split clamp preserves next interval");
    *reinterpret_cast<void **>(owner.data()+0x28)=nullptr;
    const auto stale=actual;
    for(int i=0;i<4;++i){builder(nullptr,scene.data(),&count,actual.data());require(actual==stale,"absent-camera early return never compounds stale ranges");}
    for(unsigned invalid:{0,1,5,8,999}){auto before=actual;require(!native_shadow_range::extend(invalid,actual.data())&&actual==before,"unsupported counts untouched");}
    for(float bad:{0.f,-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){
        auto value=actual;value[2]=bad;auto before=value;require(!native_shadow_range::extend(4,value.data())&&!std::memcmp(before.data(),value.data(),sizeof(value)),"malformed distances untouched");}
    MH_DisableHook(reinterpret_cast<void *>(base+native_shadow_range::binary::builder_rva));MH_RemoveHook(reinterpret_cast<void *>(base+native_shadow_range::binary::builder_rva));VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
    std::cout<<"Native U4 range builder: "<<checks<<" checks passed.\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}
