#include "../src/render_scale_settings.hpp"
#include "../src/dlaa_runtime.hpp"
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>
unsigned checks=0;
void require(bool ok,const char *what){++checks;if(!ok)throw std::runtime_error(what);}
int main()try {
    wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);
    auto path=std::filesystem::path(temp)/(L"Chloe-render-scale-"+std::to_wstring(GetCurrentProcessId())+L".ini");
    require(!std::filesystem::exists(path),"new isolated settings file");
    require(render_scale::load(path.c_str()).preset==0,"existing installs default native");
    WritePrivateProfileStringW(L"Unrelated",L"Keep",L"yes",path.c_str());
    for(int preset=0;preset<5;++preset)for(int custom:{-2,1,35,73,100,400}) {
        require(render_scale::save(path.c_str(),{preset,custom}),"actual INI save");
        WritePrivateProfileStringW(nullptr,nullptr,nullptr,path.c_str());
        auto restored=render_scale::load(path.c_str());
        require(restored.preset==preset&&restored.custom==render_scale::clamp_percent(custom),"settings round trip");
    }
    wchar_t keep[16]{};GetPrivateProfileStringW(L"Unrelated",L"Keep",L"",keep,16,path.c_str());require(std::wstring(keep)==L"yes","unrelated settings preserved");
    for(unsigned native:{1u,2u,1920u,2560u,3440u,3840u,16384u})for(int scale=-5;scale<110;++scale){
        auto value=render_scale::dimension(native,scale);require(value>0&&value<=native,"all custom values bounded");
        if(scale>=100)require(value==native,"100 percent exactly native");
    }
    // An edit between width and height cannot combine dimensions from two
    // percentages. Dynamic limits must follow that same latched query.
    std::map<std::string,unsigned> values{{"Width",3440},{"Height",1440},{"OutWidth",2293},{"OutHeight",960},
        {"DLSS.Get.Dynamic.Max.Render.Width",3440},{"DLSS.Get.Dynamic.Min.Render.Height",1}};
    auto original=[&](void *,const char *key,unsigned *out)->dlaa_runtime::Result{*out=values.at(key);return dlaa_runtime::success;};
    dlaa_runtime::Query q;unsigned value=0;int parameters=0;
    dlaa_runtime::get_ui(q,true,&parameters,original,&parameters,"OutWidth",&value,67);require(value==2304,"quality width");
    dlaa_runtime::get_ui(q,true,&parameters,original,&parameters,"OutHeight",&value,50);require(value==964,"latched quality height despite concurrent change");
    dlaa_runtime::get_ui(q,true,&parameters,original,&parameters,"DLSS.Get.Dynamic.Min.Render.Height",&value,50);require(value==964,"latched dynamic limits");
    dlaa_runtime::get_ui(q,true,&parameters,original,&parameters,"OutWidth",&value,50);require(value==1720,"next query applies new percentage");
    std::filesystem::remove(path);std::cout<<"Render-scale policy and persistence: "<<checks<<" checks passed.\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}
