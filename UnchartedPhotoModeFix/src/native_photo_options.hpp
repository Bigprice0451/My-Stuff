#pragma once

#include "native_photo_camera.hpp"
#include "native_photo_callback.hpp"
#include "native_photo_options_guards.hpp"
#include "native_photo_npc_visibility.hpp"
#include <algorithm>
#include <bitset>
#include <cstdio>
#include <limits>
#include <mutex>

namespace native_photo_options
{
// Values exposed to the panel use the same percentages as the game's menu.
// Only this adapter knows the native storage units. See NATIVE-PHOTO-OPTIONS.md.
enum class Field : unsigned
{
    dof, distance, blur, fov, roll, hide, filter, filter_strength, frame, logo,
    exposure, grain, vignette, vignette_size, vignette_strength, sharpness,
    chromatic, saturation, motion_blur, count
};
inline constexpr unsigned count=static_cast<unsigned>(Field::count);
constexpr unsigned index(Field field){return static_cast<unsigned>(field);}
enum class Storage { byte, integer, scalar, smooth, lens };
struct Control
{
    std::uintptr_t rva;
    Storage storage;
    float minimum,maximum,divisor=1;
    std::uintptr_t ui_index=0,changed=0,dirty=0;
    bool invert=false;
};
inline constexpr std::array<Control,count> controls{{
    {0x3EC2919,Storage::byte,0,1},
    {0x3EC292C,Storage::smooth,0.5f,100,1,0x3EC294C},
    {0x3EC293C,Storage::smooth,0,100,100,0x3EC2950},
    {0x3EC2614,Storage::lens,20,100},
    {0x3EC25DC,Storage::lens,-180,180},
    {0x3EC2598,Storage::integer,0,5},
    {0x3EC2954,Storage::integer,0,63},
    {0x3EC2968,Storage::scalar,0,100,100,0x3EC296C},
    {0x3EC2680,Storage::integer,0,63},
    {0x3EC27C0,Storage::integer,0,4},
    {0x3EC2910,Storage::scalar,0,200,200,0x3EC290C,0x3EC2918,0x3FE0F1C},
    {0x3EC2904,Storage::scalar,0,100,100,0x3EC2900,0x3EC2908},
    {0x3EC298C,Storage::byte,0,1},
    {0x3EC2994,Storage::scalar,0,200,200,0x3EC2998,0,0x3FE0F19},
    {0x3EC2990,Storage::scalar,0,100,100,0x3EC299C},
    {0x3EC29A4,Storage::scalar,0.2f,200,200,0x3EC29A0,0x3EC29AC},
    {0x3EC29B4,Storage::scalar,0,200,200,0x3EC29B0,0x3EC29BC},
    {0x3EC29C4,Storage::scalar,0,200,200,0x3EC29C0,0x3EC29CC,0,true},
    {0x3EC29D4,Storage::scalar,0,100,100,0x3EC29D0,0x3EC29E0,0x3FE0F1D}
}};
using Values=std::array<float,count>;
using Names=std::array<std::array<char,96>,64>;
struct Snapshot
{
    bool available=false,pending=false,write_blocked=false;
    std::uint64_t epoch=0;
    Values values{},minimum{},maximum{};
    unsigned filters=0,frames=0;
    Names filter_names{},frame_names{};
    float dof_blend=0;
};

class Runtime
{
public:
    using Localize=const char *(*)(void *,std::uint32_t);
    bool initialize(std::uintptr_t base,std::size_t size,bool hash_verified)
    {
        base_=0;invalidate();
        if(!camera_.initialize(base,size,hash_verified))return false;
        for(const auto &guard:layout::guards)
        {
            std::array<std::uint8_t,32> actual{};SIZE_T copied=0;
            if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(base+guard.rva),
                actual.data(),guard.size,&copied)||copied!=guard.size||
                std::memcmp(actual.data(),guard.bytes.data(),guard.size))return false;
        }
        base_=base;localize_=reinterpret_cast<Localize>(base+layout::localize);return true;
    }
    Snapshot snapshot()const
    {
        std::lock_guard guard(lock_);auto result=state_;
        for(unsigned i=0;i<count;++i)if(pending_.test(i))result.values[i]=requested_[i];
        result.pending=pending_.any();return result;
    }
    bool request(Field field,float value,std::uint64_t epoch)
    {
        std::lock_guard guard(lock_);const auto i=index(field);
        if(i>=count||!state_.available||epoch!=state_.epoch||!valid(i,value))return false;
        pending_.set(i);requested_[i]=value;return true;
    }
    bool request_reset(std::uint64_t epoch)
    {
        std::lock_guard guard(lock_);
        if(!state_.available||epoch!=state_.epoch)return false;
        requested_=entry_;pending_.set();return true;
    }
    bool request_reset(Field field,std::uint64_t epoch)
    {
        std::lock_guard guard(lock_);const auto i=index(field);
        if(i>=count||!state_.available||epoch!=state_.epoch)return false;
        requested_[i]=entry_[i];pending_.set(i);return true;
    }
    bool install_visibility(){return base_&&visibility_.install(base_);}
    // Native PhotoUpdate owns all writes and consumes these controls normally.
    // In particular, no renderer pointers, shader values, or clocks are patched.
    void synchronize_before_original()
    {
        native_photo_callback::Action action;if(!action)return;
        std::lock_guard guard(lock_);
        native_photo_camera::Snapshot camera{};
        if(!sample(camera)){clear();return;}
        refresh(camera);
        if(!state_.available)return;
        if(pending_.any())
        {
            bool accepted=writable(base_+0x3EC258C,0x460)&&writable(base_+0x3FE0F19,0x20);
            if(pending_[index(Field::fov)]||pending_[index(Field::roll)])
            {
                const auto fov=pending_[index(Field::fov)]?requested_[index(Field::fov)]:camera.fov.target;
                const auto roll=pending_[index(Field::roll)]?requested_[index(Field::roll)]:camera.roll.target;
                accepted=accepted&&camera_.validate_restore_lens(camera,fov,roll);
                if(accepted)accepted=camera_.restore_lens(camera,fov,roll);
            }
            if(accepted)
                for(unsigned i=0;i<count;++i)if(pending_[i]&&controls[i].storage!=Storage::lens)store(i,requested_[i]);
            state_.write_blocked=!accepted;pending_.reset();
        }
    }
    void synchronize_after_original()
    {
        native_photo_callback::Action action;if(!action)return;
        std::lock_guard guard(lock_);native_photo_camera::Snapshot camera{};
        if(!sample(camera)){clear();return;}refresh(camera);
    }
    // OnDeactivate already restores the native photo-mode layers and character
    // visibility. Discard requests before it runs; never reapply a stale choice.
    void invalidate(){std::lock_guard guard(lock_);clear();}

private:
    friend struct TestAccess;
    std::uintptr_t base_=0;
    Localize localize_=nullptr;
    native_photo_camera::Runtime camera_;
    NpcVisibility visibility_;
    mutable std::mutex lock_;
    Snapshot state_{};
    Values sampled_{},entry_{},requested_{};
    std::bitset<count> pending_;
    native_photo_camera::Snapshot context_{};
    unsigned filters_=0,frames_=0;

    bool valid(unsigned i,float value)const
    {
        return std::isfinite(value)&&value>=state_.minimum[i]&&value<=state_.maximum[i]&&
            ((controls[i].storage!=Storage::integer&&controls[i].storage!=Storage::byte)||std::floor(value)==value);
    }
    void clear()
    {
        auto epoch=state_.epoch;
        if(state_.available&&epoch!=std::numeric_limits<std::uint64_t>::max())++epoch;
        state_={};state_.epoch=epoch;pending_.reset();context_={};visibility_.set(false);
    }
    bool sample(native_photo_camera::Snapshot &camera)
    {
        if(!base_||!camera_.read(camera))return false;
        if(!native_photo::read(camera.config.data+0x448,filters_)||!filters_||filters_>64||
            !native_photo::read(camera.config.data+0x418,frames_)||!frames_||frames_>64)return false;
        // One bounded read of resident Photo controls, rather than one kernel
        // read per slider on every frame. Resource fields between controls are
        // never dereferenced or written.
        constexpr std::uintptr_t first=0x3EC2598;
        std::array<std::byte,0x450> bytes{};
        if(!native_photo::read(base_+first,bytes))return false;
        for(unsigned i=0;i<count;++i)
        {
            const auto &c=controls[i];const auto *p=bytes.data()+c.rva-first;
            float value=0;
            if(c.storage==Storage::byte)value=std::to_integer<unsigned>(*p);
            else if(c.storage==Storage::integer){int integer=0;std::memcpy(&integer,p,4);value=float(integer);}
            else
            {
                std::memcpy(&value,p+((c.storage==Storage::smooth||c.storage==Storage::lens)?4:0),4);
                value=(c.invert?1-value:value)*c.divisor;
            }
            if(!std::isfinite(value))return false;
            sampled_[i]=value;
        }
        return sampled_[index(Field::dof)]<=1&&sampled_[index(Field::hide)]>=0&&sampled_[index(Field::hide)]<=5&&
            sampled_[index(Field::filter)]>=0&&sampled_[index(Field::filter)]<filters_&&
            sampled_[index(Field::frame)]>=0&&sampled_[index(Field::frame)]<frames_;
    }
    void refresh(const native_photo_camera::Snapshot &camera)
    {
        if(!state_.available||context_.level!=camera.level||context_.config!=camera.config||
            state_.filters!=filters_||state_.frames!=frames_)
        {
            clear();if(state_.epoch==std::numeric_limits<std::uint64_t>::max())return;
            ++state_.epoch;state_.available=true;context_=camera;
            state_.filters=filters_;state_.frames=frames_;
            for(unsigned i=0;i<count;++i){state_.minimum[i]=controls[i].minimum;state_.maximum[i]=controls[i].maximum;}
            state_.maximum[index(Field::filter)]=float(filters_-1);
            state_.maximum[index(Field::frame)]=float(frames_-1);
            if(visibility_.installed())state_.maximum[index(Field::hide)]=6;
            state_.minimum[index(Field::fov)]=camera.minimum_fov;state_.maximum[index(Field::fov)]=camera.maximum_fov;
            // Restore exactly the settings observed on entry, within valid UI
            // limits (the native sharpness default can legitimately be zero).
            for(unsigned i=0;i<count;++i)entry_[i]=std::clamp(sampled_[i],state_.minimum[i],state_.maximum[i]);
            entry_[index(Field::fov)]=std::clamp(camera.fov.entry_default,camera.minimum_fov,camera.maximum_fov);
            entry_[index(Field::roll)]=std::clamp(camera.roll.entry_default,-180.0f,180.0f);
            read_names(camera.config.data,0x450,8,filters_,state_.filter_names,"Filter");
            read_names(camera.config.data,0x420,24,frames_,state_.frame_names,"Frame");
        }
        state_.values=sampled_;
        if(sampled_[index(Field::hide)]!=5)visibility_.set(false);
        if(visibility_.enabled())state_.values[index(Field::hide)]=6;
        native_photo::read(base_+0x3EC291C,state_.dof_blend);
    }
    void read_names(std::uintptr_t config,std::uintptr_t offset,unsigned stride,unsigned size,Names &names,const char *fallback)
    {
        std::uintptr_t table=0;if(!native_photo::read(config+offset,table))return;
        for(unsigned i=0;i<size;++i)
        {
            auto &name=names[i];std::snprintf(name.data(),name.size(),i?"%s %u":"None",fallback,i);
            std::uint32_t hash=0;if(!native_photo::read(table+i*stride,hash))continue;
            // Same lookup and calling convention used by the native menu.
            // Called once per Photo session, inside the native update scope.
            const auto text=localize_(reinterpret_cast<void *>(base_+0x3679750),hash);
            if(!text)continue;
            for(unsigned n=0;n<name.size()-1;++n)
            {
                char value=0;if(!native_photo::read(reinterpret_cast<std::uintptr_t>(text)+n,value))break;
                name[n]=value;if(!value)break;
            }
            name.back()=0;
        }
    }
    static bool writable(std::uintptr_t address,std::size_t size)
    {
        MEMORY_BASIC_INFORMATION page{};
        if(!VirtualQuery(reinterpret_cast<void *>(address),&page,sizeof(page))||page.State!=MEM_COMMIT||
            (page.Protect&(PAGE_GUARD|PAGE_NOACCESS))||address+size>reinterpret_cast<std::uintptr_t>(page.BaseAddress)+page.RegionSize)return false;
        const auto protection=page.Protect&0xFF;
        return protection==PAGE_READWRITE||protection==PAGE_WRITECOPY||protection==PAGE_EXECUTE_READWRITE||protection==PAGE_EXECUTE_WRITECOPY;
    }
    template<class T> void put(std::uintptr_t rva,T value){std::memcpy(reinterpret_cast<void *>(base_+rva),&value,sizeof(value));}
    void settle(std::uintptr_t rva,float value){put(rva,value);put(rva+4,value);put(rva+12,0.0f);}
    void store(unsigned i,float value)
    {
        if(i==index(Field::hide)){visibility_.set(value==6);if(value==6)value=5;}
        const auto &c=controls[i];float native=value/c.divisor;if(c.invert)native=1-native;
        if(c.storage==Storage::byte)put(c.rva,static_cast<std::uint8_t>(value));
        else if(c.storage==Storage::integer)put(c.rva,static_cast<std::int32_t>(value));
        else if(c.storage==Storage::smooth)settle(c.rva,native);
        else put(c.rva,native);
        if(c.ui_index)
        {
            if(i==index(Field::vignette_size)||i==index(Field::vignette_strength))put(c.ui_index,value);
            else put(c.ui_index,static_cast<std::int32_t>(std::lround(i==index(Field::distance)?value*10:value)));
        }
        if(c.changed)put(c.changed,std::uint8_t{1});
        if(c.dirty)put(c.dirty,std::uint8_t{1});
        if(i==index(Field::motion_blur))put(0x3FE0F24,native); // native menu's paired control
    }
};
}
