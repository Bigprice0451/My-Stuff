#pragma once
#include "lockpick_camera_profile.hpp"
#include <mutex>

namespace action_camera
{
// Retain only fresh native curve values, never an actor/controller pointer.
// A controller copy with the same generation/owner uses the same baseline.
// The caller owns live memory; lookup never dereferences a cached address.
class CurveTransition
{
    struct Identity
    {
        std::uintptr_t type=0,owner=0;
        std::uint32_t generation=0,owner_generation=0,settings=0;
        bool operator==(const Identity &) const=default;
    };
    static Identity identity(const std::byte *p)
    {
        Identity key{};
        std::memcpy(&key.type,p,8);std::memcpy(&key.generation,p+0xBC,4);
        std::memcpy(&key.owner,p+0x108,8);std::memcpy(&key.owner_generation,p+0x110,4);
        std::memcpy(&key.settings,p+0x11C,4);return key;
    }
    struct Slot {Identity key{};std::array<std::byte,settings_prefix_size> native{};std::uint64_t touched=0;};
    std::array<Slot,16> slots_{};
    std::uint64_t serial_=0;
    std::mutex mutex_;
public:
    void remember(const void *camera,const std::byte *native)
    {
        const auto key=identity(static_cast<const std::byte *>(camera));
        if(!key.generation||!unrestricted(native))return;
        std::lock_guard guard(mutex_);
        auto *chosen=&*std::min_element(slots_.begin(),slots_.end(),[](const Slot &a,const Slot &b){return a.touched<b.touched;});
        for(auto &slot:slots_)if(slot.key==key){chosen=&slot;break;}
        chosen->key=key;chosen->touched=++serial_;
        std::memcpy(chosen->native.data(),native,settings_prefix_size);
    }
    static bool apply_weight(std::byte *record,Activity activity,View view,unsigned vertical,float weight)
    {
        if(weight>=1)return apply(record,activity,view,vertical);
        const auto original=[&]{std::array<std::byte,settings_prefix_size> copy{};std::memcpy(copy.data(),record,copy.size());return copy;}();
        if(!apply(record,activity,view,vertical))return false;
        for(std::size_t at=0x64;at<=0xC8;at+=4)
            number(record,at,weight<=0?scalar(original.data(),at):scalar(original.data(),at)+(scalar(record,at)-scalar(original.data(),at))*weight);
        number(record,vertical_input_speed,weight<=0?scalar(original.data(),vertical_input_speed):
            scalar(original.data(),vertical_input_speed)+(scalar(record,vertical_input_speed)-scalar(original.data(),vertical_input_speed))*weight);
        return true;
    }
    bool refresh(void *camera,Activity activity,View view,unsigned vertical,float weight)
    {
        auto *p=static_cast<std::byte *>(camera);const auto key=identity(p);
        if(!key.generation||!unrestricted(p+0x5C0))return false;
        std::lock_guard guard(mutex_);
        for(auto &slot:slots_)if(slot.touched&&slot.key==key)
        {
            auto desired=slot.native;
            if(!apply_weight(desired.data(),activity,view,vertical,weight))return false;
            // Only the fields owned by the existing camera profile may change.
            for(const auto offset:std::array<std::size_t,19>{0x84,0x88,0x8C,0x90,0x94,0x98,0x9C,0xA0,0xA4,0xA8,
                0x6C,0xB4,0x68,0xB0,0x64,0xAC,0x70,0xB8,vertical_input_speed})
                std::memcpy(p+0x5C0+offset,desired.data()+offset,4);
            slot.touched=++serial_;return true;
        }
        return false; // Unknown generation retains its native-owned record.
    }
};
}
