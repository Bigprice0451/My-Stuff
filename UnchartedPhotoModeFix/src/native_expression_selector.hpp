#pragma once

#include "native_photo_camera.hpp"
#include "native_photo_callback.hpp"
#include "diagnostic_history.hpp"
#include <limits>
#include <mutex>

namespace native_expression
{
struct Choice { const char *label; std::uint32_t label_hash; std::int32_t frame; };
inline constexpr Choice choices[] = {
    {"None",0x4FA5FB9C,0},{"Pucker",0xB3AA1911,0},{"Cross-eye",0xDCDA928E,1},
    {"Oh no!",0xBC3840E7,2},{"Model",0x18AECB13,3},{"Duck Face",0xAFC5C4E6,4},
    {"Grrr!",0xF7CD89E0,5},{"Gross",0xE84EB3DD,6},{"Wink",0xA01A2F15,7},
    {"Smile",0xA686AE7B,8},{"Grin",0x66224E66,9}
};
namespace layout
{
inline constexpr std::uintptr_t selected=0x3EC2974, getter=0x7DF810, setter=0x7DF820,
    apply=0xC14670, config=0x30716E8, player=0x3EEBE80;
struct Guard {std::uintptr_t rva;std::array<std::uint8_t,32> bytes;std::size_t size;};
inline constexpr Guard guards[] = {
    {getter,{0x8B,0x05,0x5E,0x31,0x6E,0x03,0xC3},7},
    {setter,{0x89,0x15,0x4E,0x31,0x6E,0x03,0x8B,0xC2,0xC3},9},
    {apply,{0x41,0x56,0x48,0x81,0xEC,0xD0,0x04,0x00,0x00},9},
    {0xC1556D,{0xE8,0xFE,0xF0,0xFF,0xFF},5},
    {0xC147DD,{0x48,0x8B,0x05,0x90,0xE1,0x2A,0x03,0x85,0xC0,0x75,0x21},11},
    {0xC147F1,{0x4C,0x89,0x7B,0x28,0x4C,0x89,0x7B,0x30,0xC6,0x43,0x3D,0x01},12},
    {0xC148DA,{0x49,0x8B,0x8E,0x78,0x04,0x00,0x00,0x48,0x63,0xD0,0x8B,0x44,0xD1,0x04},14},
    {0x1D508B,{0x48,0x8B,0x43,0x08,0x48,0x85,0xC0,0x74,0x08,0x8B,0x40,0x58,0x39,0x43,0x10,0x74,0x08},17},
};
}
enum class Status : std::uint8_t
{unavailable,ready,pending,selected,reset,external_change,stale_session,invalid_configuration,wrong_thread,native_failure,exhausted};
struct Snapshot
{
    bool initialized=false,available=false,pending=false,owns_choice=false;
    std::int32_t current_index=-1;
    std::uint64_t epoch=0;
    Status status=Status::unavailable;
};

// No detour, timer, file access or animation-buffer ownership. The host queues
// from ReShade, brackets its existing original PhotoUpdate in callback scopes,
// and calls release before Space/exit. Host executable SHA verification is required.
class Runtime
{
public:
    using BeforeChange=void (*)();
    using Get=std::int32_t (*)(const void *);
    using Set=std::int32_t (*)(void *,std::int32_t);
    using Apply=void (*)();
    Runtime()=default;
    Runtime(const Runtime &)=delete;
    Runtime &operator=(const Runtime &)=delete;

    // Initialize once before callbacks start. A second initialization cannot
    // abandon a selected native layer or replace live function pointers.
    bool initialize(std::uintptr_t base,std::size_t size,bool host_hash_verified,BeforeChange before_change)
    {
        Lock lock(gate_);
        if(attempted_)return state_.initialized&&base==base_&&before_change==before_change_;
        attempted_=true;
        if(!host_hash_verified||size!=native_photo_camera::layout::image_size||!before_change||
            base<0x10000||base>std::numeric_limits<std::uintptr_t>::max()-size)return false;
        for(const auto &guard:layout::guards)
        {
            std::array<std::uint8_t,32> actual{};
            if(!region(base+guard.rva,guard.size,true,false)||
                !read_bytes(base+guard.rva,actual.data(),guard.size)||
                std::memcmp(actual.data(),guard.bytes.data(),guard.size))return false;
        }
        if(!region(base+layout::selected,4,false,true)||
            !region(base+native_photo_camera::layout::active,1,false,false))return false;
        base_=base;before_change_=before_change;
        get_=reinterpret_cast<Get>(base+layout::getter);
        set_=reinterpret_cast<Set>(base+layout::setter);
        apply_=reinterpret_cast<Apply>(base+layout::apply);
        state_.initialized=true;
        return true;
    }

    Snapshot snapshot() const
    {
        Lock lock(gate_,false);auto result=state_;result.pending=pending_.valid||inside_change_;
        if(result.pending)result.status=Status::pending;
        return result;
    }
    bool request(std::int32_t index,std::uint64_t epoch)
    {
        Lock lock(gate_);
        if(!valid_index(index)||!state_.available||epoch!=state_.epoch||!epoch)return false;
        pending_={true,index,epoch};return true;
    }
    // UI-safe. Return only after any earlier facial release callback finishes,
    // so the caller may then queue a custom face without that earlier callback
    // erasing its new request. Reentrant owner-thread cancellation is supported.
    void cancel()
    {
        std::lock_guard action(change_gate_);
        Lock lock(gate_);pending_={};advance_cancel();
    }

    void synchronize_before_original()
    {
        if(!authorized_callback())return;
        {Lock lock(gate_);if(!pending_.valid)return;}
        Native observed{};
        if(!sample(observed)) {invalidate(sample_failure_);return;}
        Pending command{};std::uint64_t cancellation=0;
        {
            Lock lock(gate_);refresh(observed);
            command=pending_;pending_={};cancellation=cancel_generation_;
            if(!command.valid||!state_.available||command.epoch!=state_.epoch)return;
            if(inside_change_)return;
            inside_change_=true;
        }
        std::lock_guard action(change_gate_);
        {
            Lock lock(gate_);
            if(cancellation!=cancel_generation_||!state_.available||state_.epoch!=command.epoch)
            {inside_change_=false;state_.status=Status::stale_session;return;}
        }
        // No publication gate is held while the callback completes the facial
        // consumer/capture barrier. The action gate linearizes a later UI cancel
        // before it submits a custom face to a separate runtime.
        before_change_();
        Native confirmed{};
        const bool same=sample(confirmed)&&confirmed.identity==observed.identity&&
            confirmed.index==observed.index;
        {
            Lock lock(gate_);inside_change_=false;
            if(!same||!state_.available||state_.epoch!=command.epoch||cancellation!=cancel_generation_)
            {state_.status=Status::stale_session;return;}
            // This guarded leaf only stores the int; it cannot re-enter us or
            // the engine. Keep the small gate until the store completes so UI
            // cancellation linearizes either before or after the accepted edit.
            native_photo_callback::Action native_action;
            if(!native_action||!region(base_+layout::selected,4,false,true)||
                !native_photo::strictly_frozen(base_)||
                set_(nullptr,command.index)!=command.index||get_(nullptr)!=command.index)
            {state_.status=Status::native_failure;return;}
            state_.current_index=command.index;last_applied_=command.index;
            state_.owns_choice=command.index!=0;
            state_.status=command.index ? Status::selected:Status::reset;
            history_command_=true;
        }
        // The host now invokes the original PhotoUpdate exactly once. That
        // original path alone creates/loads/samples a nonzero native choice.
    }

    void after_original()
    {
        if(!authorized_callback())return;
        Native observed{};
        if(!sample(observed)){invalidate(sample_failure_);return;}
        Lock lock(gate_);refresh(observed);
        if(history_index_!=state_.current_index||history_epoch_!=state_.epoch||history_command_)
        {
            diagnostic_history::record("native_expression_observed",[&]{return
                "\"epoch\":"+std::to_string(state_.epoch)+",\"index\":"+std::to_string(state_.current_index)+
                ",\"name\":"+diagnostic_history::quote(choices[state_.current_index].label)+
                ",\"source\":\"original game selector\",\"observation\":\"after native Photo update\"";});
            history_index_=state_.current_index;history_epoch_=state_.epoch;history_command_=false;
        }
    }

    // Authorized native callback only. Preserve a different native-menu choice made after our
    // selection. For our still-current choice, None's original native path zeros
    // layer weights synchronously before the host releases scene clocks.
    bool release()
    {
        if(!authorized_callback())return false;
        std::lock_guard action(change_gate_);
        Native previous{};bool owned=false;std::int32_t expected=-1;
        {
            Lock lock(gate_);pending_={};advance_cancel();
            owned=state_.owns_choice;expected=last_applied_;previous.identity=identity_;
            if(!owned){retire(Status::unavailable);return true;}
            if(inside_change_)return false;
            inside_change_=true;
        }
        Native current{};
        bool valid=sample(current)&&current.identity==previous.identity;
        const bool context_was_valid=valid;
        bool result=valid;
        const bool external=valid&&current.index!=expected;
        if(valid&&!external)
        {
            before_change_();
            Native confirmed{};
            valid=sample(confirmed)&&confirmed.identity==current.identity&&confirmed.index==expected&&
                valid_none_layer(confirmed.identity.animation);
            result=valid;
            if(valid)
            {
                native_photo_callback::Action native_action;
                Native final{};
                result=native_action&&sample(final)&&final.identity==confirmed.identity&&final.index==expected&&
                    valid_none_layer(final.identity.animation)&&
                    region(base_+layout::selected,4,false,true)&&native_photo::strictly_frozen(base_)&&
                    set_(nullptr,0)==0&&get_(nullptr)==0;
                if(result)
                {
                    // If native deactivation cannot be confirmed, retain this
                    // zero-index cleanup obligation so a second resume attempt
                    // cannot mistake our own None write for an external change.
                    {Lock lock(gate_);last_applied_=0;state_.current_index=0;}
                    apply_(); // None branch: no layer allocation or clip load.
                }
                result=result&&get_(nullptr)==0&&valid_none_layer(confirmed.identity.animation,true);
            }
        }
        {
            Lock lock(gate_);inside_change_=false;
            if(!result&&context_was_valid)
                state_.status=Status::native_failure;
            else retire(external ? Status::external_change : result ? Status::reset:Status::stale_session);
        }
        return result;
    }

private:
    friend struct TestAccess;
    struct Lock
    {
        SRWLOCK &gate;bool exclusive;
        explicit Lock(SRWLOCK &g,bool x=true):gate(g),exclusive(x)
        {if(x)AcquireSRWLockExclusive(&gate);else AcquireSRWLockShared(&gate);}
        ~Lock(){if(exclusive)ReleaseSRWLockExclusive(&gate);else ReleaseSRWLockShared(&gate);}
    };
    struct Identity
    {
        native_photo_camera::AssetReference config{};
        std::uintptr_t table=0,indirect=0,player=0,animation=0,level_manager=0,level=0;
        std::uint32_t generation=0;
        std::int32_t stage=-1;
        bool operator==(const Identity &) const=default;
    };
    struct Native{Identity identity{};std::int32_t index=-1;};
    struct Pending{bool valid=false;std::int32_t index=0;std::uint64_t epoch=0;};
    struct TableEntry{std::uint32_t label_hash;std::int32_t frame;};
    mutable SRWLOCK gate_=SRWLOCK_INIT;
    // Only actions acquire this gate; ordinary observation/snapshot does not.
    // Animation consumers never acquire it. Order: change gate -> state gate;
    // the state gate is always released before the host facial barrier.
    std::recursive_mutex change_gate_;
    Snapshot state_{};Pending pending_{};Identity identity_{};
    int history_index_=-1;std::uint64_t history_epoch_=0;bool history_command_=false;
    std::uintptr_t base_=0;BeforeChange before_change_=nullptr;
    Get get_=nullptr;Set set_=nullptr;Apply apply_=nullptr;
    // Diagnostic last accepted native callback worker; never an ownership token.
    DWORD thread_=0;bool attempted_=false,inside_change_=false;
    std::int32_t last_applied_=-1;
    std::uint64_t cancel_generation_=0;
    Status sample_failure_=Status::unavailable;

    static bool valid_index(std::int32_t index){return index>=0&&index<static_cast<std::int32_t>(std::size(choices));}
    static bool read_bytes(std::uintptr_t address,void *target,std::size_t size)
    {
        SIZE_T copied=0;
        return address>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(address),
            target,size,&copied)&&copied==size;
    }
    static bool region(std::uintptr_t address,std::size_t size,bool executable,bool writable)
    {
        MEMORY_BASIC_INFORMATION page{};
        if(address+size<address||!VirtualQuery(reinterpret_cast<void *>(address),&page,sizeof(page))||
            page.State!=MEM_COMMIT||(page.Protect&(PAGE_GUARD|PAGE_NOACCESS))||
            address+size>reinterpret_cast<std::uintptr_t>(page.BaseAddress)+page.RegionSize)return false;
        const DWORD p=page.Protect&0xFF;
        const bool x=p==PAGE_EXECUTE_READ||p==PAGE_EXECUTE_READWRITE||p==PAGE_EXECUTE_WRITECOPY;
        const bool w=p==PAGE_READWRITE||p==PAGE_WRITECOPY||p==PAGE_EXECUTE_READWRITE||p==PAGE_EXECUTE_WRITECOPY;
        return (!executable||x)&&(!writable||w)&&p!=PAGE_EXECUTE;
    }
    bool authorized_callback()
    {
        Lock lock(gate_);
        if(!state_.initialized)return false;
        const auto caller=GetCurrentThreadId();
        if(native_photo_callback::authorized()){thread_=caller;return true;}
        state_.status=Status::wrong_thread;return false;
    }
    void advance_cancel()
    {
        if(cancel_generation_==std::numeric_limits<std::uint64_t>::max())
        {pending_={};state_.available=false;state_.status=Status::exhausted;}
        else ++cancel_generation_;
    }
    void retire(Status status)
    {
        if(state_.available||state_.owns_choice||pending_.valid)
            if(state_.epoch!=std::numeric_limits<std::uint64_t>::max())++state_.epoch;
        state_.available=false;state_.owns_choice=false;state_.current_index=-1;
        state_.status=status;pending_={};identity_={};last_applied_=-1;
    }
    void invalidate(Status status){Lock lock(gate_);retire(status);}
    void refresh(const Native &observed)
    {
        if(!state_.available||identity_!=observed.identity)
        {
            retire(Status::ready);
            if(state_.epoch==std::numeric_limits<std::uint64_t>::max()||
                cancel_generation_==std::numeric_limits<std::uint64_t>::max())
            {state_.status=Status::exhausted;return;}
            ++state_.epoch;state_.available=true;identity_=observed.identity;
        }
        if(state_.owns_choice&&observed.index!=last_applied_)
        {state_.owns_choice=false;last_applied_=-1;state_.status=Status::external_change;}
        state_.current_index=observed.index;
    }
    bool sample_once(Native &out)
    {
        auto &id=out.identity;
        struct Handle{std::uintptr_t indirect;std::uint32_t generation,padding;} handle{};
        std::array<std::uint8_t,0x1A8> player{};
        std::array<std::uint8_t,0x18> config_fields{};
        std::array<TableEntry,std::size(choices)> table{};
        std::uint32_t generation=0,animation_hash=0,count=0,type=0;
        std::uintptr_t vtable=0,reciprocal=0;
        if(!native_photo::read(base_+layout::config,id.config)||!id.config.data||!id.config.resource||
            !id.config.name_id||!native_photo::read(id.config.resource+0x58,generation)||
            generation!=id.config.generation||!native_photo::read(id.config.data+0x46C,config_fields))return false;
        std::memcpy(&animation_hash,config_fields.data(),4);std::memcpy(&count,config_fields.data()+4,4);
        std::memcpy(&id.table,config_fields.data()+12,8);
        if(animation_hash!=0x87EA5D8D||count!=std::size(choices)||!native_photo::read(id.table,table))return false;
        for(std::size_t i=0;i<table.size();++i)
            if(table[i].label_hash!=choices[i].label_hash||table[i].frame!=choices[i].frame)return false;
        sample_failure_=Status::stale_session;
        if(!native_photo::read(base_+layout::player,handle)||!handle.indirect||!handle.generation||
            !native_photo::read(handle.indirect+8,id.player)||!native_photo::read(id.player,player))return false;
        id.indirect=handle.indirect;id.generation=handle.generation;
        std::memcpy(&vtable,player.data(),8);std::memcpy(&reciprocal,player.data()+0xA8,8);
        std::memcpy(&generation,player.data()+0xBC,4);std::memcpy(&type,player.data()+0x170,4);
        std::memcpy(&id.animation,player.data()+0x1A0,8);
        if(vtable!=base_+0x2A4BFE8||reciprocal!=id.indirect||generation!=id.generation||
            type!=0x3F334972||id.animation<0x10000||
            !native_photo::read(base_+native_photo_camera::layout::level_manager,id.level_manager)||
            !native_photo::read(id.level_manager+0x170,id.level)||!id.level||
            !native_photo::read(id.level_manager+0x178,id.stage))return false;
        out.index=get_(nullptr);
        return valid_index(out.index);
    }
    bool sample(Native &out)
    {
        sample_failure_=Status::unavailable;
        native_photo_callback::Action native_action;
        if(!native_action)return false;
        // A single in-image byte in ordinary gameplay; no actor/table scan or
        // native getter invocation until Photo Mode is actually active.
        if(!base_||*reinterpret_cast<volatile std::uint8_t *>(base_+native_photo_camera::layout::active)!=1||
            !native_photo::strictly_frozen(base_))return false;
        Native first{},second{};sample_failure_=Status::invalid_configuration;
        if(!sample_once(first))return false;
        sample_failure_=Status::invalid_configuration;
        if(!sample_once(second)||first.identity!=second.identity||first.index!=second.index)return false;
        out=second;return true;
    }
    static bool valid_none_layer(std::uintptr_t animation,bool require_inactive=false)
    {
        std::uint32_t count=0;std::uintptr_t entries=0;
        if(!native_photo::read(animation+0x28,count)||count>64||
            !native_photo::read(animation+0x30,entries)||(count&&!entries))return false;
        for(std::size_t i=0;i<count;++i)
        {
            std::array<std::uint8_t,0x20> entry{};std::uint32_t hash=0;std::uintptr_t layer=0;
            if(!native_photo::read(entries+i*0x20,entry))return false;
            std::memcpy(&hash,entry.data(),4);std::memcpy(&layer,entry.data()+8,8);
            if(entry[0x14]&&hash==0x92D9442C)
            {
                if(!layer)return true;
                if(!region(layer+0x28,0x16,false,true))return false;
                if(!require_inactive)return true;
                std::array<std::uint8_t,0x16> state{};
                if(!native_photo::read(layer+0x28,state)||state[0x15]!=1)return false;
                for(std::size_t j=0;j<16;++j)if(state[j])return false;
                return true;
            }
        }
        return true; // Native None safely returns when no Photo layer exists.
    }
};
}
