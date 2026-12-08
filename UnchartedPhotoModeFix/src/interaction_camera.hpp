#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace interaction_camera
{
using Vector=std::array<float,4>;
enum class Kind { none, map_writing, lever, outdoor_lever, phone_photo };
enum class Side { automatic, chloe_left, chloe_right };
struct Observation
{
    Kind kind=Kind::none;
    float phase=0;
    std::uintptr_t player=0;
    std::uintptr_t player_handle=0;
    std::uint32_t generation=0;
    std::array<float,16> root{};
};
inline std::uintptr_t owner_identity(const Observation &value) noexcept
{return value.player_handle?value.player_handle:value.player;}
// Validated in capture-20260920-190912-949-1d8696. Do not broaden to the
// generic Script state, interior preset, or every animation containing 'lever'.
inline Kind clip_kind(std::uint32_t clip) noexcept
{
    if(clip==0x807B0362)return Kind::lever; // rur-hub-shrines-puzzle-shrine-reset---chloe
    if(clip==0x778714AA)return Kind::outdoor_lever; // rur-hub-spigot--chloe
    if(clip==0xF252D9F9)return Kind::map_writing; // chloe-map-sketch, live gesture-1 resource
    if(clip==0x5220C894)return Kind::phone_photo; // clo-photo-op-take-pic
    return Kind::none;
}
template<class Reader,class T> bool field(Reader &read,std::uintptr_t at,std::size_t offset,T &out)
{
    return at>=0x10000 && at<0x7FFFFFFFFFFF && offset<0x10000 && read(at+offset,&out,sizeof(out));
}
template<class Reader> bool observe(Reader &read,std::uintptr_t base,Observation &out,bool map=true,bool phone=false)
{
    std::uintptr_t handle=0,player=0,vtable=0,animation=0,data=0,machine=0,current=0,descriptor=0,table=0;
    std::uint32_t generation=0,actual=0,type=0,state=0,count=0,capacity=0;
    std::uint8_t photo=0;
    if(!read(base+0x3EC258C,&photo,1)||photo>1)return false;
    if(photo){out={};return true;}
    if(!read(base+0x3EEBE80,&handle,8)||!read(base+0x3EEBE88,&generation,4)||!generation||
       !field(read,handle,8,player)||!field(read,player,0xBC,actual)||actual!=generation||
       !field(read,player,0,vtable)||vtable!=base+0x2A4BFE8||
       !field(read,player,0x170,type)||type!=0x3F334972||
       !field(read,player,0x1A0,animation)||!field(read,animation,0x20,data)||
       !field(read,data,0x1C0,out.root))return false;
    for(float x:out.root)if(!std::isfinite(x)||std::abs(x)>100000)return false;
    // These camera profiles use metres and an upright, unscaled actor basis.
    // Reject a replaced/partial transform rather than projecting through it.
    for(unsigned axis=0;axis<3;++axis)
    {
        float length=0;for(unsigned j=0;j<3;++j)length+=out.root[axis*4+j]*out.root[axis*4+j];
        if(std::abs(length-1.f)>.05f)return false;
    }
    if(std::abs(out.root[4])>.05f||std::abs(out.root[5]-1.f)>.05f||std::abs(out.root[6])>.05f||
       std::abs(out.root[0]*out.root[8]+out.root[2]*out.root[10])>.05f)return false;
    out.player=player;out.player_handle=handle;out.generation=generation;out.kind=Kind::none;
    if(!field(read,player,0xC0,machine)||!field(read,machine,0,current)||
       !field(read,current,0x10,descriptor)||!field(read,descriptor,0x18,state))return false;
    const auto same_owner=[&]{
        std::uintptr_t confirmed=0;std::uint32_t live_generation=0;
        return read(base+0x3EEBE80,&confirmed,8)&&confirmed==handle&&
            read(base+0x3EEBE88,&live_generation,4)&&live_generation==generation&&
            field(read,handle,8,confirmed)&&confirmed==player&&
            field(read,player,0xBC,actual)&&actual==generation&&
            field(read,player,0xC0,confirmed)&&confirmed==machine&&
            field(read,machine,0,confirmed)&&confirmed==current;
    };
    // Inspect (0xA92FAAF1) intentionally retains the native camera.
    const bool script=state==0x25D76468;
    // Map writing is an overlay gesture during Move, not a Script base clip.
    if(!script&&(!map||state!=0xE1939F43))return same_owner();
    if(!field(read,animation,0x28,count)||!field(read,animation,0x2C,capacity)||
       count>64||capacity>128||count>capacity||!field(read,animation,0x30,table))return false;
    std::array<std::byte,64*32> entries{};
    if(count&&!read(table,entries.data(),count*32))return false;
    unsigned inspected=0;bool completed_outdoor=false;
    for(std::uint32_t i=0;i<count;++i)
    {
        const auto *entry=entries.data()+i*32;
        std::uint32_t name=0;std::uintptr_t layer=0;
        std::memcpy(&name,entry,4);std::memcpy(&layer,entry+8,8);
        if((name!=0x7339D08C&&name!=0x66B82091)||entry[20]!=std::byte{1})continue;
        if(name==0x7339D08C&&!script)continue;
        if(name==0x66B82091&&!map)continue;
        std::uintptr_t groups=0;std::uint32_t groups_count=0;
        if(!field(read,layer,0,vtable)||vtable!=base+0x2B0ABB0||
           !field(read,layer,0x4F8,groups)||!field(read,layer,0x500,groups_count)||groups_count>16)return false;
        std::array<std::uintptr_t,16> group_rows{};
        if(groups_count&&!read(groups,group_rows.data(),groups_count*8))return false;
        for(std::uint32_t g=0;g<groups_count;++g)
        {
            std::uintptr_t instances=0;std::uint16_t instance_count=0;
            if(!field(read,group_rows[g],0,instances)||!field(read,group_rows[g],0x12,instance_count)||
               instance_count>16||(inspected+=instance_count)>32)return false;
            std::array<std::uintptr_t,16> pointers{};
            if(instance_count&&!read(instances,pointers.data(),instance_count*8))return false;
            for(std::uint16_t n=0;n<instance_count;++n)
            {
                std::uint32_t clip=0;
                if(!field(read,pointers[n],0,vtable)||vtable<base||vtable>=base+0x7047000||
                   !field(read,pointers[n],0x118,clip))return false;
                const auto kind=clip_kind(clip);
                if((kind==Kind::map_writing&&map&&name==0x66B82091)||
                   ((kind==Kind::lever||kind==Kind::outdoor_lever||(kind==Kind::phone_photo&&phone))&&script&&name==0x7339D08C))
                {
                    float phase=0;
                    if(!field(read,pointers[n],0x168,phase)||!std::isfinite(phase)||phase<0||phase>1.01f)return false;
                    out.kind=kind;out.phase=phase;
                }
                // The completed outdoor lever clip blends into a new authored
                // shot while Script remains active. Never hold that next shot.
                if(clip==0x187AE500)completed_outdoor=true;
            }
            std::uintptr_t confirmed=0;std::uint16_t confirmed_count=0;
            if(!field(read,group_rows[g],0,confirmed)||confirmed!=instances||
               !field(read,group_rows[g],0x12,confirmed_count)||confirmed_count!=instance_count)return false;
        }
        std::uintptr_t confirmed_groups=0;std::uint32_t confirmed_count=0;
        if(!field(read,layer,0x4F8,confirmed_groups)||confirmed_groups!=groups||
           !field(read,layer,0x500,confirmed_count)||confirmed_count!=groups_count)return false;
    }
    if(completed_outdoor&&out.kind==Kind::outdoor_lever)out.kind=Kind::none;
    std::uintptr_t confirmed=0;std::uint32_t confirmed_count=0;
    return field(read,animation,0x30,confirmed)&&confirmed==table&&
        field(read,animation,0x28,confirmed_count)&&confirmed_count==count&&same_owner();
}

struct Framing { Vector eye,target; };
// In the complete spigot capture the next authored shot starts at phase .903.
// Ease out during the preceding half-second, finishing before that handoff.
// Animation phase, rather than a frame count or wall clock, also survives a
// pause or time-scale change without shifting the transition into the next shot.
inline float outdoor_phase_weight(float phase) noexcept
{
    if(!std::isfinite(phase))return 0;
    const float t=std::clamp((phase-.78f)/.12f,0.f,1.f);
    return std::clamp(1.f-t*t*t*(t*(t*6.f-15.f)+10.f),0.f,1.f);
}
// Metres in the character's root coordinates (Y up, +Z forward). These two
// profiles come from held Photo Mode views in the 191136 / 191344 recordings.
// The target is the recorded forward ray's intersection with local Z = 0.
inline Framing framing(Kind kind,Side side) noexcept
{
    if(kind==Kind::map_writing)return {{-.2729f,.9559f,-1.0963f,1},{-.27246f,.93594f,0.f,1}};
    if(kind==Kind::outdoor_lever)return {{.1671f,.8204f,-1.0504f,1},{.0544f,.8791f,0,1}};
    // 60921d: measured displacement from the cropped phone shot to the held
    // reference, unpanned into the entry basis. See export_phone_framing_fixture.py.
    if(kind==Kind::phone_photo)return {{-.3587935f,.9617292f,-1.2115831f,1},{-.3587935f,.9617292f,0,1}};
    if(side==Side::chloe_right)return {{.4531f,.9282f,-.9675f,1},{.2846f,.9176f,0,1}};
    return {{-.1734f,1.0132f,-1.2507f,1},{-.5192f,1.0164f,0,1}};
}

// Phone photos retain their accepted shared-focus calibration. Map writing
// uses CompactOrbit: translating a body pivot out into surrounding walls
// is inappropriate for this close, freely panned view.
class FocusShift
{
public:
    void reset() noexcept{*this={};}
    bool active() const noexcept{return engaged_||weight_>0;}
    bool needs_reference(const Observation &value,bool requested) const noexcept
    {
        return requested&&value.kind!=Kind::none&&(!active()||kind_!=value.kind||
            player_!=owner_identity(value)||generation_!=value.generation);
    }
    void update(const Observation &value,bool requested,double seconds,const Vector &back,const Vector &reference_eye) noexcept
    {
        if(!value.player||!std::isfinite(seconds)||!std::isfinite(back[0])||!std::isfinite(back[2])){reset();return;}
        if(player_&&(player_!=owner_identity(value)||generation_!=value.generation))reset();
        const bool enabled=requested&&value.kind==Kind::phone_photo;
        if(needs_reference(value,enabled))
        {
            reset();
            const auto profile=framing(value.kind,Side::chloe_left);
            for(unsigned i=0;i<3;++i)
            {
                shift_[i]=value.root[12+i]+profile.eye[0]*value.root[i]+
                    profile.eye[1]*value.root[4+i]+profile.eye[2]*value.root[8+i]-reference_eye[i];
                if(!std::isfinite(shift_[i])||std::abs(shift_[i])>4.f){reset();return;}
            }
            entry_yaw_=std::atan2(back[0],back[2]);kind_=value.kind;
        }
        const double dt=has_time_?std::clamp(seconds-last_time_,0.,.10):0.;
        has_time_=true;last_time_=seconds;player_=owner_identity(value);generation_=value.generation;
        engaged_=enabled;
        weight_=std::clamp(weight_+static_cast<float>(dt)*(enabled?4.f:-2.5f),0.f,1.f);
    }
    bool apply(Vector &focus,const Vector &back) const noexcept
    {
        if(weight_<=0)return false;
        for(float x:focus)if(!std::isfinite(x))return false;
        const float length=std::hypot(back[0],back[2]);
        if(!std::isfinite(length)||length<.01f||length>1.1f)return false;
        const float yaw=std::atan2(back[0],back[2])-entry_yaw_,c=std::cos(yaw),s=std::sin(yaw);
        const float amount=weight_*weight_*(3.f-2.f*weight_);
        focus[0]+=(c*shift_[0]+s*shift_[2])*amount;
        focus[1]+=shift_[1]*amount;
        focus[2]+=(-s*shift_[0]+c*shift_[2])*amount;
        return true;
    }
private:
    Vector shift_{};
    std::uintptr_t player_=0;std::uint32_t generation_=0;
    Kind kind_=Kind::none;
    double last_time_=0;float entry_yaw_=0,weight_=0;
    bool has_time_=false,engaged_=false;
};

// Only transient camera-space framing is retained. No engine pointer is ever
// written or used for a later read; every observation resolves its owners anew.
class Blend
{
public:
    void reset() noexcept { *this={}; }
    void update(const Observation &value,bool requested,Side side,double seconds,const Vector &back,float current_arc=.5f) noexcept
    {
        if(!std::isfinite(seconds)||!std::isfinite(back[0])||!std::isfinite(back[2])){reset();return;}
        const bool enabled=requested&&value.kind!=Kind::none;
        const bool replaced=player_ && (player_!=owner_identity(value)||generation_!=value.generation);
        if(replaced)reset();
        const double delta=has_time_?std::clamp(seconds-last_time_,0.,.10):0.;
        has_time_=true;
        last_time_=seconds;root_=value.root;player_=owner_identity(value);generation_=value.generation;
        if(enabled&&(!engaged_||kind_!=value.kind))
        {
            entry_yaw_=std::atan2(back[0],back[2]);
            entry_arc_=std::isfinite(current_arc)?std::clamp(current_arc,0.f,1.f):.5f;
            kind_=value.kind;side_=side;side_chosen_=side!=Side::automatic;
        }
        engaged_=enabled;
        weight_=std::clamp(weight_+static_cast<float>(delta)*(enabled?1.f/.25f:-1.f/.40f),0.f,1.f);
    }
    bool active() const noexcept{return engaged_||weight_>0;}
    float entry_arc() const noexcept{return entry_arc_;}
    bool adjust(bool eye,Vector &native,const Vector &reference,const Vector &focus,const Vector &back) noexcept
    {
        if(!engaged_&&weight_<=0)return false;
        for(auto x:native)if(!std::isfinite(x))return false;
        for(auto x:focus)if(!std::isfinite(x))return false;
        for(auto x:reference)if(!std::isfinite(x))return false;
        const float length=std::hypot(back[0],back[2]);
        if(!std::isfinite(length)||length<.01f||length>1.1f)return false;
        // Use the native look target, not a guessed 'important object'. Keep
        // its horizontal composition and freeze the decision for this event.
        // If eye is evaluated first, wait for target to choose the same side.
        if(!side_chosen_)
        {
            if(eye)return false;
            const float local_x=(reference[0]-root_[12])*root_[0]+(reference[2]-root_[14])*root_[2];
            side_=local_x>0?Side::chloe_right:Side::chloe_left;side_chosen_=true;
        }
        const auto profile=framing(kind_,side_);
        Vector point=eye?profile.eye:profile.target;
        if(eye)
        {
            const float radius=std::max(.25f,std::hypot(reference[0]-focus[0],reference[2]-focus[2]));
            const float radius_scale=std::clamp(std::hypot(native[0]-focus[0],native[2]-focus[2])/radius,.5f,2.f);
            point[0]*=radius_scale;point[2]*=radius_scale;
        }
        const float yaw=std::atan2(back[0],back[2])-entry_yaw_,c=std::cos(yaw),s=std::sin(yaw);
        const float world_x=point[0]*root_[0]+point[2]*root_[8],world_z=point[0]*root_[2]+point[2]*root_[10];
        Vector desired{root_[12]+c*world_x+s*world_z,
            root_[13]+point[1]+native[1]-reference[1],root_[14]-s*world_x+c*world_z,native[3]};
        const float amount=weight_*weight_*(3.f-2.f*weight_);
        for(unsigned i=0;i<3;++i)native[i]+=(desired[i]-native[i])*amount;
        return amount>0;
    }
    float weight() const noexcept{return weight_;}
    float amount() const noexcept{return weight_*weight_*(3.f-2.f*weight_);}
private:
    std::array<float,16> root_{};
    std::uintptr_t player_=0;std::uint32_t generation_=0;
    double last_time_=0;float weight_=0,entry_yaw_=0,entry_arc_=.5f;
    Kind kind_=Kind::none;Side side_=Side::automatic;
    bool has_time_=false,engaged_=false,side_chosen_=false;
};
} // namespace interaction_camera
