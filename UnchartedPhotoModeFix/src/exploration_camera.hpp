#pragma once
#include <Windows.h>
#include <mutex>
#include <atomic>
#include "compact_interaction_camera.hpp"
#include "cinematic_state.hpp"

namespace exploration_camera
{
using interaction_camera::field;
using interaction_camera::Vector;
using interaction_camera::Framing;
// The six shipped ordinary walking/combat Strafe profiles. A shared controller
// type alone does not establish exploration: ledges and interactions reuse it.
inline constexpr std::array<std::uint32_t,6> standard_profiles{
    0x4D6F85DE,0x61F21116,0xD974D484,0x209F39BF,0x402C7B27,0xDD31D0FC};
inline bool standard_profile(std::uint32_t sid)
{return std::find(standard_profiles.begin(),standard_profiles.end(),sid)!=standard_profiles.end();}
struct Identity
{
    std::uintptr_t owner=0;
    std::uint32_t generation=0,owner_generation=0,settings=0;
    bool operator==(const Identity &) const=default;
};
struct Context {Identity camera{};interaction_camera::Observation player{};};
inline bool read(std::uintptr_t at,void *to,std::size_t size)
{
    if(at<0x10000||at>=0x7FFFFFFFFFFF||!size||size>8192)return false;
    SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(at),to,size,&got)&&got==size;
}
template<class Reader> bool context(Reader &reader,std::uintptr_t base,Context &out)
{
    const auto cinematic=cinematic_state::read_active(base,reader);
    if(!cinematic||*cinematic||!interaction_camera::observe(reader,base,out.player,true,true)||
       !out.player.player||out.player.kind!=interaction_camera::Kind::none)return false;
    std::uintptr_t machine=0,current=0,pending=0,descriptor=0;
    std::uint32_t state=0;
    if(!field(reader,out.player.player,0xC0,machine)||!field(reader,machine,0,current)||
       !field(reader,machine,8,pending)||pending||!field(reader,current,0x10,descriptor)||
       !field(reader,descriptor,0x18,state)||state!=0xE1939F43)return false;
    std::uintptr_t handle=0,manager=0,head=0,node=0,type=0;
    std::uint32_t generation=0,actual=0;
    if(!reader(base+0x697AD50,&handle,8)||!reader(base+0x697AD58,&generation,4)||!generation||
       !field(reader,handle,8,manager)||!field(reader,manager,0xBC,actual)||actual!=generation||
       !field(reader,manager,0x100,head)||!field(reader,head,0,node))return false;
    bool found=false;unsigned visited=0;
    while(node!=head)
    {
        std::uintptr_t next=0,controller_handle=0,controller=0;std::uint32_t controller_generation=0,index=1;
        if(++visited>32||!field(reader,node,0,next)||!field(reader,node,0x10,controller_handle)||
           !field(reader,node,0x18,controller_generation)||!controller_handle||!controller_generation||
           !field(reader,controller_handle,8,controller)||!field(reader,controller,0,type)||
           !field(reader,controller,0xBC,actual)||actual!=controller_generation)return false;
        if(type!=base+0x2BB7D50) // The dormant Photo/manual controller is always listed.
        {
            if(found||type!=base+0x298E820||!field(reader,controller,0x128,index)||index)return false;
            auto &key=out.camera;key.generation=controller_generation;
            if(!field(reader,controller,0x108,key.owner)||!field(reader,controller,0x110,key.owner_generation)||
               !field(reader,controller,0x11C,key.settings)||!standard_profile(key.settings)||
               key.owner!=out.player.player_handle||key.owner_generation!=out.player.generation)return false;
            found=true;
        }
        node=next;
    }
    // A state transition during this observation is a rejection, not exploration.
    std::uintptr_t confirmed=0;
    return found&&field(reader,machine,0,confirmed)&&confirmed==current&&
        field(reader,machine,8,confirmed)&&!confirmed&&field(reader,handle,8,confirmed)&&confirmed==manager;
}

class Runtime
{
    std::mutex mutex_;
    Context accepted_{};
    interaction_camera::CompactOrbit orbit_{};
    std::atomic<bool> active_{false};
    double began_=0;
    bool returning_=false;
    // Root-local metres. Original native lens, manual pan and collision remain
    // in charge. The example is a composition reference, not measured geometry.
    static constexpr Framing profile{{.40f,.80f,-1.05f,1},{0,.98f,0,1}};
    void clear() {active_.store(false,std::memory_order_relaxed);orbit_.reset();began_=0;returning_=false;}
public:
    bool active() const {return active_.load(std::memory_order_relaxed);}
    void cancel() {std::lock_guard guard(mutex_);clear();}
    bool request(std::uintptr_t base,double now)
    {
        std::lock_guard guard(mutex_);
        if(active()){returning_=true;return true;}
        Context observed{};auto reader=read;
        if(!context(reader,base,observed))return false;
        accepted_=observed;orbit_.reset();began_=now;returning_=false;active_.store(true,std::memory_order_relaxed);return true;
    }
    // Once per presentation while active. A ledge/aim/script/cinematic takeover
    // cancels the temporary view; it never changes any saved action-camera option.
    void validate(std::uintptr_t base)
    {
        if(!active())return;
        Context current{};auto reader=read;
        std::lock_guard guard(mutex_);
        if(!context(reader,base,current)||current.camera!=accepted_.camera)clear();
    }
    template<class Reference> void apply(std::uintptr_t base,void *camera,void *output,const void *focus,const void *back,
                                         double now,Reference reference)
    {
        if(!active()||!camera||!output||!focus||!back)return;
        std::lock_guard guard(mutex_);if(!active())return;
        // Every curve query rechecks its own live identity AND current player
        // state. Thus a new camera can never inherit the shot between presents.
        auto reader=read;const auto at=reinterpret_cast<std::uintptr_t>(camera);
        std::uintptr_t type=0,machine=0,current=0,pending=0,descriptor=0,owner=0;
        Identity key{};std::uint32_t state=0,index=1;std::uint8_t photo=1;
        if(!field(reader,at,0,type)||type!=base+0x298E820||!field(reader,at,0x128,index)||index||
           !field(reader,at,0xBC,key.generation)||!field(reader,at,0x108,key.owner)||
           !field(reader,at,0x110,key.owner_generation)||!field(reader,at,0x11C,key.settings)||key!=accepted_.camera||
           !reader(base+0x3EC258C,&photo,1)||photo||!field(reader,key.owner,8,owner)||owner!=accepted_.player.player||
           !field(reader,owner,0xC0,machine)||!field(reader,machine,0,current)||!field(reader,machine,8,pending)||pending||
           !field(reader,current,0x10,descriptor)||!field(reader,descriptor,0x18,state)||state!=0xE1939F43)
        {clear();return;}
        const auto cinematic=cinematic_state::read_active(base,reader);
        if(!cinematic||*cinematic){clear();return;}
        Vector point{},anchor{},direction{};
        std::memcpy(point.data(),output,sizeof(point));std::memcpy(anchor.data(),focus,sizeof(anchor));
        // Use canonical native pan for calibration, never an inverse candidate.
        std::memcpy(direction.data(),static_cast<const std::byte *>(camera)+0x330,sizeof(direction));
        Framing baseline{};
        const bool hold=!returning_&&now<began_+.40+7.;
        if(orbit_.needs_reference(accepted_.player,hold)&&!reference(baseline)){clear();return;}
        orbit_.update(accepted_.player,hold,now,anchor,direction,baseline,&profile);
        std::memcpy(direction.data(),back,sizeof(direction));
        if(orbit_.apply(point,anchor,direction))std::memcpy(output,point.data(),sizeof(point));
        if(!hold&&!orbit_.active())clear();
    }
};
}
