#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aiming_hud
{
inline constexpr double opacity_multiplier=0.64;
inline constexpr std::size_t path_capacity=192, max_components=8;

// Learn the actual movie path from the weapon HUD script's initialization.
// Do not select by screen position: the crosshair and world must be unaffected.
inline bool weapon_path(const char *property,std::array<char,path_capacity> &out)
{
    if(!property)return false;
    std::size_t length=0;
    while(length<path_capacity&&property[length])++length;
    constexpr char suffix[]="weaponHud.colorUpdateDelta";
    constexpr auto suffix_size=sizeof(suffix)-1;
    if(length==path_capacity||length<suffix_size||
       std::memcmp(property+length-suffix_size,suffix,suffix_size)||
       (length>suffix_size&&property[length-suffix_size-1]!='.'))return false;
    const auto parent_length=length-(sizeof(".colorUpdateDelta")-1);
    std::size_t components=1;
    for(std::size_t i=0;i<parent_length;++i)
        if(property[i]=='.')
        {if(!i||property[i-1]=='.')return false;++components;}
    if(components>=max_components)return false;
    out.fill(0);std::memcpy(out.data(),property,parent_length);return true;
}

// Iggy path objects are 40 bytes in the bundled, signature-checked runtime.
// They borrow the parent/name; stack storage is sufficient until the native update returns.
struct alignas(8) ValuePath { std::array<std::byte,40> bytes{}; };
struct Api
{
    void *(*root)(void *)=nullptr;
    int (*name)(void *,void *,const char *)=nullptr;
    int (*get)(void *,std::uint32_t,void *,double *)=nullptr;
    int (*set)(void *,std::uint32_t,void *,double)=nullptr;
};
enum class OpacityStatus : unsigned { no_root, invalid_path, read_failed, invalid_alpha, write_failed, applied };
// Paths live only for one native UI callback. Persistent state below holds
// identity and numbers, never these borrowed Iggy path objects.
class AlphaProperty
{
public:
    AlphaProperty(const Api &api,void *movie,const std::array<char,path_capacity> &path):api_(api),names_(path)
    {
        void *parent=api_.root(movie);
        if(!parent)return;
        status=OpacityStatus::invalid_path;
        char *part=names_.data();std::size_t used=0;
        while(*part&&used<max_components-1)
        {
            char *end=std::strchr(part,'.');if(end)*end=0;
            auto *next=&paths_[used++];if(!api_.name(next,parent,part))return;
            parent=next;if(!end)break;part=end+1;
        }
        if(!used||used>=max_components)return;
        if(!api_.name(&paths_[used],parent,"alpha"))return;
        alpha_=&paths_[used];
        get_result=api_.get(alpha_,0,nullptr,&value);
        if(get_result!=0){status=OpacityStatus::read_failed;alpha_=nullptr;return;}
        if(!std::isfinite(value)||value<0||value>1)
        {status=OpacityStatus::invalid_alpha;alpha_=nullptr;return;}
    }
    bool valid() const{return alpha_!=nullptr;}
    bool set(double next){return alpha_&&api_.set(alpha_,0,nullptr,next)!=0;}
    double value=0;int get_result=-1;OpacityStatus status=OpacityStatus::no_root;
private:
    Api api_;std::array<char,path_capacity> names_{};
    std::array<ValuePath,max_components> paths_{};void *alpha_=nullptr;
};

// The native update starts from its own unfaded alpha. After it finishes, the
// chosen multiplier remains for the entire render interval. Same-call restore
// defeated deferred display preparation in earlier versions.
class FrameOpacity
{
public:
    void forget(){movie_=nullptr;}
    void *movie()const{return movie_;}
    bool restore(const Api &api,void *current_movie)
    {
        if(!movie_||movie_!=current_movie)return true;
        AlphaProperty property(api,current_movie,path_);
        forget();
        if(!property.valid())return false;
        // If another native writer replaced our value, it owns the new fade.
        // Never divide by a multiplier (zero is a supported user setting).
        if(std::abs(property.value-written_)>0.000001)return true;
        return property.set(native_);
    }
    bool apply(const Api &api,void *current_movie,const std::array<char,path_capacity> &path,double multiplier)
    {
        status=OpacityStatus::invalid_alpha;
        if(movie_||!std::isfinite(multiplier)||multiplier<0||multiplier>=1)return false;
        AlphaProperty property(api,current_movie,path);
        status=property.status;get_result=property.get_result;original=property.value;
        if(!property.valid())return false;
        const double next=property.value*multiplier;
        if(!property.set(next)){status=OpacityStatus::write_failed;return false;}
        native_=property.value;written_=next;path_=path;movie_=current_movie;
        status=OpacityStatus::applied;return true;
    }
    OpacityStatus status=OpacityStatus::no_root;int get_result=-1;double original=0;
private:
    void *movie_=nullptr;std::array<char,path_capacity> path_{};double native_=0,written_=0;
};
}
