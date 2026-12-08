#include "../src/aiming_hud_opacity.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
using namespace aiming_hud;
namespace
{
unsigned checks=0;int set_calls=0;double alpha=1,drawn=0;bool missing=false,read_failed=false,set_failed=false;
int movie=1;std::vector<std::string> parts;
void require(bool result,const char *why){++checks;if(!result){std::cerr<<why<<'\n';std::exit(1);}}
void *root(void *p){require(p==&movie,"wrong movie");return missing?nullptr:&movie;}
int name(void *out,void *parent,const char *part)
{require(out&&parent,"null path");parts.emplace_back(part);return 1;}
int get(void *,std::uint32_t index,void *key,double *out)
{require(index==0&&!key,"getter ABI changed");*out=alpha;return read_failed?1:0;}
int set(void *,std::uint32_t index,void *key,double value)
{require(index==0&&!key,"setter ABI changed");++set_calls;if(set_failed)return 0;alpha=value;return 1;}
}
int main()
{
    std::array<char,path_capacity> path{};
    for(const char *bad:{"reticle.colorUpdateDelta","weaponSelect.colorUpdateDelta","myweaponHud.colorUpdateDelta",
        "weaponHud.alpha",".weaponHud.colorUpdateDelta","root..weaponHud.colorUpdateDelta",
        "a.b.c.d.e.f.g.weaponHud.colorUpdateDelta"})require(!weapon_path(bad,path),"nonweapon or malformed path accepted");
    require(!weapon_path(nullptr,path),"null path accepted");
    const std::string long_path(192,'a');require(!weapon_path(long_path.c_str(),path),"overlong path accepted");
    require(weapon_path("weaponHud.colorUpdateDelta",path)&&std::string(path.data())=="weaponHud","root weapon path");
    require(weapon_path("hud.main0.weaponHud.colorUpdateDelta",path),"nested weapon path");
    const Api api{root,name,get,set};
    FrameOpacity fade;
    for(double multiplier:{0.,.25,.64}) for(double native:{0.,.1,.35,.8,1.})
    {
        alpha=native;
        for(int frame=0;frame<200;++frame)
        {
            require(fade.restore(api,&movie),"restore before native animation failed");
            require(alpha==native,"native animation saw faded alpha");
            parts.clear();
            require(fade.apply(api,&movie,path,multiplier),"fade was not applied");
            // Rendering is a later operation, after apply has already returned.
            drawn=alpha;require(drawn==native*multiplier,"deferred draw ignored slider");
            require(parts==std::vector<std::string>{"hud","main0","weaponHud","alpha"},"crosshair/root targeted");
        }
        require(fade.restore(api,&movie)&&alpha==native,"native alpha did not return");
    }
    alpha=.8;require(fade.apply(api,&movie,path,.64),"partial fade");
    alpha=.3;require(fade.restore(api,&movie)&&alpha==.3,"external native fade overwritten");
    require(fade.apply(api,&movie,path,0),"zero opacity");
    require(alpha==0,"zero was not hidden");
    require(fade.restore(api,&movie)&&alpha==.3,"zero failed to restore native value");
    require(!fade.apply(api,&movie,path,1)&&alpha==.3,"100 percent changed native opacity");
    require(fade.apply(api,&movie,path,.5),"lifetime fixture apply");
    fade.forget();alpha=1;require(fade.restore(api,&movie)&&alpha==1,"recreated movie received stale restore");
    for(double invalid:std::array<double,4>{-1.,2.,NAN,INFINITY})
    {set_calls=0;require(!fade.apply(api,&movie,path,invalid)&&set_calls==0,"invalid slider wrote alpha");}
    for(double invalid:std::array<double,4>{-1.,2.,NAN,INFINITY})
    {alpha=invalid;set_calls=0;require(!fade.apply(api,&movie,path,.64)&&set_calls==0,"invalid alpha changed");}
    alpha=.6;missing=true;require(!fade.apply(api,&movie,path,.64),"missing movie changed");missing=false;
    read_failed=true;require(!fade.apply(api,&movie,path,.64),"failed getter changed value");read_failed=false;
    set_failed=true;require(!fade.apply(api,&movie,path,.64),"failed setter accepted");set_failed=false;
    require(alpha==.6,"failure path changed native alpha");
    std::cout<<checks<<" aiming HUD lifecycle checks passed\n";
}
