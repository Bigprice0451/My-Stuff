#pragma once
#include "native_cinematic_plan.hpp"
#include "native_photo_freeze.hpp"
#include "native_process_context.hpp"

namespace native_cinematic_rewind
{
// This adapter owns no hooks or clocks. Its only native mutation is the same
// SS SetTimeSeconds receiver used by set-animation-time-sec, under the exact
// actor's native TLS. The caller must invoke it from the refresh service's
// validated cohort commit boundary, never from a UI or background thread.
class Receiver
{
public:
    enum class Failure { none, unsupported, not_frozen, changed_scene, sequence_boundary, tls, incomplete_receiver };
    struct Result
    {
        Failure failure=Failure::none;
        std::uint32_t attempted=0,applied=0;
        bool tls_restored=true,rolled_back=false;
        explicit operator bool()const{return failure==Failure::none;}
    };
    bool initialize(std::uintptr_t base,std::size_t size,bool host_verified)
    {
        if(ready_)return base_==base&&size_==size&&host_verified;
        if(!host_verified||!base||size<0x6C66480||base>UINTPTR_MAX-size)return false;
        for(const auto &signature:signatures)
        {
            std::array<std::uint8_t,24> bytes{};
            if(!reader_(base+signature.rva,bytes.data(),bytes.size())||bytes!=signature.bytes)return false;
        }
        base_=base;size_=size;
        set_seconds_=reinterpret_cast<SetSeconds>(base+0x1E487E0);
        get_context_=reinterpret_cast<GetContext>(base+0x16A2E80);
        set_context_=reinterpret_cast<SetContext>(base+0x16A2ED0);
        ready_=true;return true;
    }
    bool ready()const{return ready_;}

    Result apply(const native_cinematic_scene::Batch &expected,float seconds)
    {
        using namespace native_cinematic_scene;
        Result result{};
        const auto fail=[&](Failure why){result.failure=why;return result;};
        if(!ready_)return fail(Failure::unsupported);
        if(!frozen_(base_))return fail(Failure::not_frozen);
        const auto current=read_scene();
        if(!current||*current!=expected)return fail(Failure::changed_scene);
        if(!target_in_loaded_sequences(expected,seconds,reader_))return fail(Failure::sequence_boundary);
        const auto fail_after_receiver=[&](Failure why)
        {
            result.failure=why;
            if(result.attempted&&result.tls_restored)
                result.rolled_back=restore_times(expected);
            return result;
        };
        // All sequence and lifetime checks precede the first receiver. The
        // native owner boundary prevents independent scheduler publication;
        // cancellation after this point cannot undo already changed frames.
        for(std::size_t i=0;i<expected.links.count;++i)
            for(std::size_t j=0;j<expected.scenes[i].actor_count;++j)
            {
                const auto &actor=expected.scenes[i].actors[j];
                const auto context=in_context(actor.actor,[&]
                {++result.attempted;set_seconds_(reinterpret_cast<void *>(actor.ss),seconds);});
                result.tls_restored=context.restored;
                if(!context)return fail_after_receiver(Failure::tls);
                std::array<std::byte,12> now{},before{};
                float actual=0;
                if(!detail::field(reader_,actor.chain,0x238,now)||
                   !detail::field(reader_,actor.chain,0x244,before)||now!=before)
                    return fail_after_receiver(Failure::incomplete_receiver);
                std::memcpy(&actual,now.data(),sizeof(actual));
                if(!std::isfinite(actual)||std::abs(actual-seconds)>0.00002f)
                    return fail_after_receiver(Failure::incomplete_receiver);
                ++result.applied;
            }
        const auto after=read_scene();
        if(!after||!same_lifetime(expected,*after))return fail_after_receiver(Failure::changed_scene);
        if(!frozen_(base_))return fail_after_receiver(Failure::not_frozen);
        return result;
    }

private:
    friend struct ReceiverTestAccess;
    using Reader=bool (*)(std::uintptr_t,void *,std::size_t);
    using SetSeconds=void (*)(void *,float);
    using GetContext=void *(*)();
    using SetContext=void (*)(void *);
    struct Signature{std::uintptr_t rva;std::array<std::uint8_t,24> bytes;};
    static constexpr std::array<Signature,3> signatures{{
        {0x1E487E0,{0x48,0x89,0x5C,0x24,0x18,0x48,0x89,0x7C,0x24,0x20,0x55,0x48,0x8D,0xAC,0x24,0xA0,0xFB,0xFF,0xFF,0x48,0x81,0xEC,0x60,0x05}},
        {0x16A2E80,{0x48,0x83,0xEC,0x28,0x8B,0x0D,0x4A,0x81,0x95,0x01,0xFF,0x15,0xA0,0x37,0xF3,0x00,0x48,0x83,0xB8,0x90,0x00,0x00,0x00,0x00}},
        {0x16A2ED0,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x81,0xEC,0x30,0x04,0x00,0x00,0x48,0x8B,0x05,0x94,0x1C,0x95,0x01,0x48,0x33,0xC4,0x48}}
    }};
    static bool process_read(std::uintptr_t at,void *out,std::size_t size)
    {
        SIZE_T copied=0;
        return at>=0x10000&&size&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(at),out,size,&copied)&&copied==size;
    }
    static bool process_write(std::uintptr_t at,const void *value,std::size_t size)
    {
        SIZE_T copied=0;
        return at>=0x10000&&size&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(at),value,size,&copied)&&copied==size;
    }
    template<class Function>native_process_context::Result in_context(std::uintptr_t actor,Function &&function)
    {
        return native_process_context::invoke(base_,
            {reader_,writer_,tls_value_,get_context_,set_context_},reinterpret_cast<void *>(actor),function);
    }
    const native_cinematic_scene::Batch *read_scene()
    {
        return native_cinematic_scene::read_batch_into(base_,size_,reader_,observed_,confirmed_,registry_)?&observed_:nullptr;
    }
    // Before worker publication, a rejected receiver may be reverted through
    // the same native same-sequence API. Never write saved controller bytes or
    // dereference replaced actors. A failed lifetime/freeze check deliberately
    // leaves rolled_back false so the caller cannot resume a partial scene.
    bool restore_times(const native_cinematic_scene::Batch &expected)
    {
        using namespace native_cinematic_scene;
        const auto current=read_scene();
        if(!frozen_(base_)||!current||!same_lifetime(expected,*current))return false;
        for(std::size_t i=0;i<expected.links.count;++i)
            for(std::size_t j=0;j<expected.scenes[i].actor_count;++j)
            {
                const auto &actor=expected.scenes[i].actors[j];
                if(!in_context(actor.actor,[&]
                    {set_seconds_(reinterpret_cast<void*>(actor.ss),actor.seconds);}))return false;
            }
        const auto restored=read_scene();
        if(!restored||!same_lifetime(expected,*restored)||!frozen_(base_))return false;
        for(std::size_t i=0;i<expected.links.count;++i)
            for(std::size_t j=0;j<expected.scenes[i].actor_count;++j)
                if(std::abs(restored->scenes[i].actors[j].seconds-expected.scenes[i].actors[j].seconds)>0.00002f)return false;
        return true;
    }
    std::uintptr_t base_=0;std::size_t size_=0;bool ready_=false;
    // Receiver calls are serialized by the rewind client's gate.
    native_cinematic_scene::Batch observed_{},confirmed_{};
    native_cinematic_scene::RegistryWorkspace registry_{};
    Reader reader_=&process_read;
    bool (*writer_)(std::uintptr_t,const void*,std::size_t)=&process_write;
    LPVOID (WINAPI *tls_value_)(DWORD)=&TlsGetValue;
    bool (*frozen_)(std::uintptr_t)=static_cast<bool (*)(std::uintptr_t)>(&native_photo::strictly_frozen);
    SetSeconds set_seconds_=nullptr;GetContext get_context_=nullptr;SetContext set_context_=nullptr;
};
}
