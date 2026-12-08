#pragma once
#include "accessory_pose.hpp"
#include "native_cloth_inventory.hpp"
#include "native_photo_freeze.hpp"
#include "thumbnail_camera.hpp"
#include "accessory_visibility.hpp"
#include "accessory_shape.hpp"
#include "native_accessory_submission.hpp"
#include "native_accessory_output.hpp"
#include <MinHook.h>
#include <atomic>

namespace accessory
{
// The game still owns its cloth jobs, GPU allocations and command submission.
// A held accessory only changes private hierarchy inputs and the freshly copied
// frame constants. Never replace a native upload pointer with heap memory.
class Runtime
{
public:
    enum class Status : std::uint8_t { unlocked, waiting, locked, releasing, changed };
    struct View {bool available=false,requested=false,hidden=false,visibility_available=false;Status status=Status::unlocked;Offset offset{};};
    using Evaluate=void *(*)(void *,void *);
    using Kick=void (*)(void *);
    bool installed()const{return installed_;}
    bool shape_saving_available()const{return output_.installed()&&submission_.installed();}
    enum class CaptureStatus {idle,pending,ready,failed};
    void request_thumbnail_subject()
    {Exclusive guard(gate_);thumbnail_subject_={};thumbnail_requested_=true;}
    thumbnail_camera::Subject thumbnail_subject()
    {Shared guard(gate_);return available_?thumbnail_subject_:thumbnail_camera::Subject{};}

    bool install(std::uintptr_t base,std::size_t size)
    {
        if(installed_)return base==base_;
        if(instance_||frame_rva+14>size)return false;
        constexpr std::array<std::uint8_t,14> guard{0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xEC};
        std::array<std::uint8_t,14> actual{};
        if(!native_photo::read(base+frame_rva,actual)||actual!=guard)return false;
        auto *target=reinterpret_cast<void *>(base+frame_rva);
        if(MH_CreateHook(target,reinterpret_cast<void *>(&frame_hook),reinterpret_cast<void **>(&frame_))!=MH_OK)return false;
        base_=base;instance_=this;
        if(MH_EnableHook(target)!=MH_OK){instance_=nullptr;MH_RemoveHook(target);return false;}
        installed_=true;
        // Failure of the optional palette adapters leaves accepted placement
        // and physics locks available. No GPU copies occur unless both match.
        if(submission_.install(base,size))output_.install(base,size,&after_output,this,&wants_output);
        return true;
    }

    void synchronize(bool frozen,const cloth_pose::Owner &owner)
    {
        transfers_.collect();
        connect_visibility();
        Exclusive guard(gate_);
        const bool available=installed_&&frozen&&owner.player&&owner.generation;
        if(!available||(available&&owner_!=owner))
        {
            drain();
            for(auto &state:states_)unlock(state);
            hidden_={};
            publish_visibility();
            if(available&&owner_!=owner){inventory_={};for(auto &state:states_)state.status=Status::unlocked;}
            parent_valid_=false;
            thumbnail_subject_={};thumbnail_requested_=false;
            publish_work();
        }
        if(available)owner_=owner;
        available_=available;
        root_.store(available?owner.data+0x1C0:0,std::memory_order_release);
        // Discover only on explicit lock intent or owner replacement. No pool
        // traversal, memory allocation or filesystem work occurs per frame.
        if(available&&needs_inventory_)
        {
            drain();
            auto reader=[](std::uintptr_t address,auto &value){return native_photo::read(address,value);};
            if(cloth_pose::read_native_inventory(base_,owner,reader,inventory_))needs_inventory_=false;
        }
        if(available&&!needs_inventory_&&(hidden_[0]||hidden_[1]))
        {
            // An outfit can replace a child while retaining the player. Do not
            // leave a checked Hide box describing an obsolete generation.
            for(unsigned index=0;index<3;++index)
                if(hidden_[index==2]&&(inventory_.mask&(1u<<index))&&!identity(index))hidden_[index==2]=false;
            publish_visibility();
        }
    }
    void release()
    {
        Exclusive guard(gate_);drain();available_=false;root_.store(0,std::memory_order_release);
        for(auto &state:states_)unlock(state);
        hidden_={};
        publish_visibility();
        parent_valid_=false;
        thumbnail_subject_={};thumbnail_requested_=false;
        publish_work();
    }
    View view(bool hair)
    {
        Shared guard(gate_);View out;out.available=available_;const unsigned first=hair?0:2,last=hair?2:3;
        out.status=Status::unlocked;out.offset=states_[first].offset;
        out.hidden=hidden_[hair?0:1];out.visibility_available=visibility_ready_;
        for(unsigned i=first;i<last;++i)
        {
            const auto &state=states_[i];out.requested|=state.requested;
            // An absent alternate hair rig must not mask the active hair lock.
            if((inventory_.mask&(1u<<i))||state.status==Status::changed)
            {
                if(state.status==Status::changed)out.status=Status::changed;
                else if(out.status!=Status::changed&&state.status!=Status::unlocked)out.status=state.status;
            }
        }
        if(out.requested&&out.status==Status::unlocked)out.status=Status::waiting;
        return out;
    }
    bool request(bool hair,bool lock)
    {
        Exclusive guard(gate_);drain();if(lock&&!available_)return false;
        for(unsigned i=hair?0:2;i<(hair?2u:3u);++i)
        {
            auto &state=states_[i];
            if(!lock)unlock(state);
            else if(!state.requested)
            {state.requested=true;state.status=Status::waiting;state.offset={};state.native_ready=false;}
        }
        if(lock)needs_inventory_=true;
        publish_work();
        return true;
    }
    bool set_offset(bool hair,const Offset &value)
    {
        Affine checked;if(!offset_matrix(value,checked))return false;
        Exclusive guard(gate_);drain();
        cancel_capture(hair);
        for(unsigned i=hair?0:2;i<(hair?2u:3u);++i)states_[i].offset=value;
        return true;
    }
    bool set_hidden(bool hair,bool hidden)
    {
        Exclusive guard(gate_);
        if(hidden&&(!available_||!visibility_ready_))return false;
        cancel_capture(hair);
        hidden_[hair?0:1]=hidden;
        publish_visibility();
        if(hidden)needs_inventory_=true;
        return true;
    }
    bool apply_placement(bool hair,const Offset &offset,bool hidden)
    {
        Affine checked;if(!offset_matrix(offset,checked))return false;
        Exclusive guard(gate_);drain();
        if(!available_||(hidden&&!visibility_ready_))return false;
        bool found=false;
        for(unsigned index=hair?0:2;index<(hair?2u:3u);++index)
            if(inventory_.mask&(1u<<index))
            {if(states_[index].status!=Status::locked||!identity(index))return false;found=true;}
        if(!found)return false;
        cancel_capture(hair);
        for(unsigned index=hair?0:2;index<(hair?2u:3u);++index)states_[index].offset=offset;
        hidden_[hair?0:1]=hidden;
        publish_visibility();
        return true;
    }

    bool capture_shape(bool hair)
    {
        Exclusive guard(gate_);drain();
        if(!shape_saving_available()||!available_)return false;
        bool found=false;
        for(unsigned i=hair?0:2;i<(hair?2u:3u);++i)if(inventory_.mask&(1u<<i))
        {if(states_[i].status!=Status::locked||!identity(i))return false;found=true;}
        if(!found)return false;
        cancel_capture(hair);const unsigned side=hair?0:1;
        captures_[side]=CaptureStatus::pending;capture_deadlines_[side]=GetTickCount64()+5000;
        for(unsigned i=hair?0:2;i<(hair?2u:3u);++i)if(inventory_.mask&(1u<<i))states_[i].capture_needed=true;
        return true;
    }
    bool restore_captured_shape(bool hair)
    {
        Exclusive guard(gate_);drain();cancel_capture(hair);
        bool found=false;
        for(unsigned i=hair?0:2;i<(hair?2u:3u);++i)if(inventory_.mask&(1u<<i))
        {if(states_[i].status!=Status::locked||!identity(i))return false;found=true;}
        if(!found)return false;
        for(unsigned i=hair?0:2;i<(hair?2u:3u);++i){states_[i].loaded_palette={};states_[i].offset={};}
        return true;
    }
    CaptureStatus take_shape(bool hair,PaletteShape &shape,Offset &offset,bool &hidden)
    {
        Exclusive guard(gate_);const unsigned side=hair?0:1;
        if(captures_[side]!=CaptureStatus::pending)return captures_[side];
        bool ready=true;
        PaletteShape candidate;candidate.hair=hair;
        for(unsigned i=hair?0:2;i<(hair?2u:3u);++i)if(inventory_.mask&(1u<<i))
        {
            auto &state=states_[i];
            if(state.status!=Status::locked||!identity(i)){cancel_capture(hair);return CaptureStatus::failed;}
            if(state.capture_ticket)
            {
                std::vector<std::byte> bytes;const auto result=transfers_.take(state.capture_ticket,bytes);
                if(result==gpu::Result::ready)
                {
                    state.capture_ticket=0;
                    const auto &rig=cloth_pose::mapping::rigs[i];std::vector<SkinMatrix> matrices(rig.count);
                    if(bytes.size()!=matrices.size()*sizeof(SkinMatrix)){cancel_capture(hair);return CaptureStatus::failed;}
                    std::memcpy(matrices.data(),bytes.data(),bytes.size());
                    if(!normalize_rig_palette(rig.identity,matrices,state.capture_object,state.capture_anchor,
                                             state.capture_offset,state.captured_palette))
                    {cancel_capture(hair);return CaptureStatus::failed;}
                }
                else if(result!=gpu::Result::pending){cancel_capture(hair);return CaptureStatus::failed;}
            }
            if(state.captured_palette.matrices.empty())ready=false;
            else candidate.rigs.push_back(state.captured_palette);
        }
        if(ready&&valid_palette_shape(candidate))
        {
            shape=std::move(candidate);offset=states_[hair?0:2].offset;hidden=hidden_[side];
            cancel_capture(hair);captures_[side]=CaptureStatus::idle;return CaptureStatus::ready;
        }
        if(GetTickCount64()>=capture_deadlines_[side]){cancel_capture(hair);return CaptureStatus::failed;}
        return CaptureStatus::pending;
    }
    bool apply_shape(const PaletteShape &shape,const Offset &offset,bool hidden)
    {
        Affine checked;if(!valid_palette_shape(shape)||!offset_matrix(offset,checked))return false;
        // Complete allocation/copy before changing the owned runtime state.
        std::array<RigPalette,3> staged{};unsigned mask=0;
        for(const auto &palette:shape.rigs)
        {const auto i=static_cast<unsigned>(*palette_rig(palette.identity));staged[i]=palette;mask|=1u<<i;}
        Exclusive guard(gate_);drain();
        const unsigned expected=inventory_.mask&(shape.hair?3u:4u);
        if(!shape_saving_available()||!available_||mask!=expected||(hidden&&!visibility_ready_))return false;
        for(unsigned i=0;i<3;++i)if(mask&(1u<<i))
            if(states_[i].status!=Status::locked||!identity(i))return false;
        cancel_capture(shape.hair);
        for(unsigned i=shape.hair?0:2;i<(shape.hair?2u:3u);++i)
        {states_[i].loaded_palette=std::move(staged[i]);states_[i].offset=offset;}
        hidden_[shape.hair?0:1]=hidden;publish_visibility();return true;
    }

    // Called after the shared hierarchy hook has completed Chloe's base segment,
    // including untouched native cutscene poses. Coordinates are copied here;
    // UI threads never inspect an unowned animation scratch allocation.
    void observe(std::uintptr_t processing)
    {
        const auto expected=root_.load(std::memory_order_acquire);if(!expected||inside_)return;
        std::uintptr_t context=0,root=0,hierarchy=0,segment=0,solved=0;
        std::array<std::uint16_t,16> record{};
        if(!native_photo::read(processing+8,context)||!native_photo::read(context+0x10,root)||root!=expected)return;
        Exclusive guard(gate_);
        if(!available_||root!=owner_.data+0x1C0||!native_photo::strictly_frozen(base_)||
           !native_photo::read(processing+0x28,hierarchy)||hierarchy!=owner_.hierarchy||
           !native_photo::read(processing+0x38,segment)||!native_photo::read(segment,record)||record[0]!=0||record[8]!=205)return;
        std::array<float,16> object{},head{},chest{};
        parent_valid_=native_photo::read(root,object)&&frame_affine(object,object_)&&
            native_photo::read(processing+0x58,solved)&&
            native_photo::read(solved+45*64,head)&&native_photo::read(solved+30*64,chest);
        Affine head_model,chest_model;
        if(parent_valid_)
        {
            float h[16],c[16];std::memcpy(h,head.data(),64);std::memcpy(c,chest.data(),64);
            parent_valid_=cloth_pose::solved_affine(h,head_model)&&cloth_pose::solved_affine(c,chest_model);
            if(parent_valid_){anchors_[0]=cloth_pose::multiply(object_,head_model);anchors_[1]=cloth_pose::multiply(object_,chest_model);}
        }
        if(parent_valid_&&thumbnail_requested_)
        {
            thumbnail_camera::Subject subject;subject.head=anchors_[0];subject.chest=anchors_[1];subject.valid=true;
            // Copy only during an explicit thumbnail request, after the owned
            // 205-joint base segment has completed. No extra per-frame scan.
            for(unsigned i=0;i<subject.points.size();++i)
            {
                float joint[16]{};Affine model;
                if(!native_photo::read(solved+i*64,joint)||!cloth_pose::solved_affine(joint,model))
                {subject.valid=false;break;}
                subject.points[i]=thumbnail_camera::point(cloth_pose::multiply(object_,model),{0,0,0});
            }
            if(subject.valid){thumbnail_subject_=subject;thumbnail_requested_=false;}
        }
    }

    void *hierarchy(void *result,void *processing,Evaluate original)
    {
        if(inside_||!callback_work_.load(std::memory_order_acquire))return original(result,processing);
        std::uintptr_t context=0,root=0,input=0,segment=0,hierarchy=0;
        const auto address=reinterpret_cast<std::uintptr_t>(processing);
        if(!native_photo::read(address+8,context)||!native_photo::read(context+0x10,root))return original(result,processing);
        Exclusive guard(gate_);
        const unsigned index=find_data(root>=0x1C0?root-0x1C0:0);
        if(index==3){guard.release();return original(result,processing);}
        if(in_flight_[index]){guard.release();return original(result,processing);}
        auto &state=states_[index];const auto child=inventory_.children[index];const auto &rig=cloth_pose::mapping::rigs[index];
        if(!state.requested)
        {
            if(state.status!=Status::releasing){guard.release();return original(result,processing);}
            in_flight_[index]=true;
            guard.release();const auto returned=original(result,processing);
            Exclusive completed(gate_);
            if(inventory_.children[index]==child&&state.status==Status::releasing)state.native_ready=true;
            finish(index);
            return returned;
        }
        std::array<std::uint16_t,16> record{};std::array<float,16> object{};Affine object_affine,anchor;
        const bool valid=parent_valid_&&available_&&native_photo::strictly_frozen(base_)&&identity(index)&&
            native_photo::read(address+0x28,hierarchy)&&hierarchy==child.hierarchy&&
            native_photo::read(address+0x38,segment)&&native_photo::read(segment,record)&&record[0]==0&&record[8]==rig.count&&
            native_photo::read(root,object)&&frame_affine(object,object_affine)&&current_anchor(index==2,anchor)&&
            native_photo::read(address+0x50,input)&&read_inputs(input,rig.count,state.workspace);
        if(!valid)
        {
            // A missed/invalid parent or child input must not leave a held GPU
            // frame paired with an unmodified follower palette.
            if(state.status==Status::locked)unlock(state);
            publish_work();
            guard.release();return original(result,processing);
        }
        Resources resources;
        if(!read_resources(child.cloth,resources))
        {if(state.status==Status::locked)invalidate(state);publish_work();guard.release();return original(result,processing);}
        if(state.status==Status::waiting)
        {
            std::array<float,16> frame{};Affine matrix;
            if(!native_photo::read(child.cloth+0x200+192,frame)||!frame_affine(frame,matrix)||
               !state.shape.capture(object_affine,anchor,matrix,{state.workspace.data(),rig.count},rig.followers))
            {guard.release();return original(result,processing);}
            state.resources=resources;state.status=Status::locked;
        }
        if(state.status!=Status::locked||resources!=state.resources||
           !state.shape.transform(object_affine,anchor,state.offset,{state.workspace.data(),rig.count},state.frame))
        {invalidate(state);publish_work();guard.release();return original(result,processing);}
        state.frame_object=object_affine;state.frame_anchor=anchor;
        // The native evaluator consumes the private input synchronously. No GPU
        // upload points at this workspace; native OutputWorld owns that step.
        const auto replacement=reinterpret_cast<std::uintptr_t>(state.workspace.data());
        std::memcpy(reinterpret_cast<void *>(address+0x50),&replacement,sizeof(replacement));
        in_flight_[index]=true;guard.release();
        inside_=true;const auto returned=original(result,processing);inside_=false;
        std::memcpy(reinterpret_cast<void *>(input+rig.followers*sizeof(body_pose::JointParams)),
            state.workspace.data()+rig.followers,(rig.count-rig.followers)*sizeof(body_pose::JointParams));
        std::memcpy(reinterpret_cast<void *>(address+0x50),&input,sizeof(input));
        Exclusive completed(gate_);finish(index);
        return returned;
    }

    // Called by the existing KickJob detour, before its optional settling reset.
    // true means the original callback has already run exactly once.
    bool invoke_kick(void *cloth,Kick original)
    {
        if(!callback_work_.load(std::memory_order_acquire))return false;
        if(inside_)
        {
            // Nested foreign cloth must not inherit the selected rig's clock.
            auto *outer=scope_;scope_=nullptr;original(cloth);scope_=outer;return true;
        }
        Exclusive guard(gate_);const unsigned index=find_cloth(reinterpret_cast<std::uintptr_t>(cloth));
        if(index==3||in_flight_[index])return false;
        auto &state=states_[index];const auto &child=inventory_.children[index];
        if(!identity(index)){invalidate(state);publish_work();return false;}
        if(state.status==Status::locked&&!native_photo::strictly_frozen(base_))unlock(state);
        const bool restoring=state.status==Status::releasing&&state.native_ready;
        if(state.status!=Status::locked&&!restoring)return false;
        Resources resources;
        if(!restoring&&(!read_resources(child.cloth,resources)||resources!=state.resources))
        {invalidate(state);publish_work();return false;}
        std::uintptr_t current=0,previous=0;
        if(restoring)
        {
            if(!native_photo::read(child.data+0x240,current)||!current||!native_photo::read(child.data+0x248,previous))return false;
            // Only the native callback writes the native reset/history fields.
            *reinterpret_cast<std::uint8_t *>(child.cloth+0x550)=1;
            std::memcpy(reinterpret_cast<void *>(child.data+0x248),&current,sizeof(current));
        }
        Scope scope{this,&state,child.cloth,!restoring};scope_=&scope;inside_=true;
        in_flight_[index]=true;guard.release();
        original(cloth);
        inside_=false;scope_=nullptr;
        Exclusive completed(gate_);
        if(restoring)
        {
            std::memcpy(reinterpret_cast<void *>(child.data+0x248),&previous,sizeof(previous));
            state.status=Status::unlocked;state.native_ready=false;
        }
        finish(index);
        return true;
    }
    static bool hold_local_time(){return scope_&&scope_->hold;}

private:
    friend struct TestAccess;
    struct Exclusive
    {
        SRWLOCK *gate;explicit Exclusive(SRWLOCK &value):gate(&value){AcquireSRWLockExclusive(gate);}
        void release(){if(gate){ReleaseSRWLockExclusive(gate);gate=nullptr;}}
        ~Exclusive(){release();}
    };
    struct Shared
    {SRWLOCK *gate;explicit Shared(SRWLOCK &value):gate(&value){AcquireSRWLockShared(gate);}~Shared(){ReleaseSRWLockShared(gate);}};
    struct Resources
    {
        std::array<std::uintptr_t,9> records{};std::uintptr_t config=0;
        bool operator==(const Resources &)const=default;
    };
    struct State
    {
        Shape shape;Offset offset{};Resources resources{};
        std::array<body_pose::JointParams,109> workspace{};
        std::array<float,16> frame{};
        Affine frame_object{},frame_anchor{},capture_object{},capture_anchor{};Offset capture_offset{};
        RigPalette loaded_palette,captured_palette;gpu::Ticket capture_ticket=0;bool capture_needed=false;
        std::array<SkinMatrix,palette_joint_limit> upload{};
        bool requested=false,native_ready=false;Status status=Status::unlocked;
    };
    struct Scope {Runtime *runtime;State *state;std::uintptr_t cloth;bool hold;};
    using Upload=void (*)(const void *,void *,void *);
    // Caller holds gate_ and has validated the exact parent/child identity.
    // Placement may publish a newer actor root between the parent observer and
    // this child evaluation. Rebase the copied joint onto that root; otherwise
    // even a correctly locked shape follows the previous frame's position.
    // Joint articulation still comes only from the owned hierarchy observer.
    bool current_anchor(bool necklace,Affine &anchor) const
    {
        std::array<float,16> root{};Affine current_object,model_anchor;
        if(!parent_valid_||!native_photo::read(owner_.data+0x1C0,root)||!frame_affine(root,current_object)||
           !cloth_pose::relative_affine(object_,anchors_[necklace],model_anchor))return false;
        anchor=cloth_pose::multiply(current_object,model_anchor);
        return true;
    }
    void connect_visibility()
    {
        // Gear may initialize later than Photo Studio. Retry discovery without
        // loading a second copy or installing another detour.
        {
            Exclusive guard(gate_);const auto now=GetTickCount64();
            if(visibility_ready_||now<next_visibility_attempt_)return;
            next_visibility_attempt_=now+1000;
        }
        const auto module=GetModuleHandleW(L"UnchartedChloeGear.addon64");
        if(!module)return;
        const auto entry=GetProcAddress(module,visibility::registration_export);
        visibility::Register registration=nullptr;
        static_assert(sizeof(registration)==sizeof(entry));
        std::memcpy(&registration,&entry,sizeof(entry));
        if(registration&&registration(visibility::version,&visibility_filter))
        {Exclusive guard(gate_);visibility_ready_=true;}
    }
    static bool visibility_filter(std::uintptr_t visual)
    {
        auto *runtime=instance_;
        if(!runtime||!visual||!runtime->visibility_work_.load(std::memory_order_acquire))return false;
        Shared guard(runtime->gate_);
        if(!runtime->available_||(!runtime->hidden_[0]&&!runtime->hidden_[1])||
           !native_photo::strictly_frozen(runtime->base_))return false;
        for(unsigned index=0;index<3;++index)
        {
            if(!runtime->hidden_[index==2]||!(runtime->inventory_.mask&(1u<<index)))continue;
            const auto &child=runtime->inventory_.children[index];std::uintptr_t current_visual=0;
            if(native_photo::read(child.process+0x198,current_visual)&&current_visual==visual&&runtime->identity(index))return true;
        }
        return false;
    }
    void publish_visibility(){visibility_work_.store(hidden_[0]||hidden_[1],std::memory_order_release);}
    static constexpr std::uintptr_t frame_rva=0x1D3F630;
    void unlock(State &state)
    {
        clear_palette(state);
        state.requested=false;
        if(state.status==Status::locked){state.status=Status::releasing;state.native_ready=false;}
        else if(state.status!=Status::releasing)state.status=Status::unlocked;
    }
    void invalidate(State &state){clear_palette(state);state.requested=false;state.status=Status::changed;state.native_ready=false;}
    void clear_palette(State &state)
    {
        if(state.capture_ticket)transfers_.cancel(state.capture_ticket);
        state.capture_ticket=0;state.capture_needed=false;
        state.loaded_palette={};state.captured_palette={};
    }
    void cancel_capture(bool hair)
    {
        for(unsigned i=hair?0:2;i<(hair?2u:3u);++i)
        {
            auto &state=states_[i];if(state.capture_ticket)transfers_.cancel(state.capture_ticket);
            state.capture_ticket=0;state.capture_needed=false;state.captured_palette={};
        }
        if(captures_[hair?0:1]==CaptureStatus::pending)captures_[hair?0:1]=CaptureStatus::failed;
    }
    bool output_buffer(unsigned index,gpu::Buffer &out)const
    {
        const auto &child=inventory_.children[index];const auto &rig=cloth_pose::mapping::rigs[index];
        std::uintptr_t context=0,list_wrapper=0,list=0,wrapper=0,resource=0,config=0,alias=0;
        std::uint32_t selected=0,count=0,extent=0;std::uint16_t stride=0;std::uint64_t offset=1;
        if(!identity(index)||!native_photo::read(child.cloth+0x7D0,alias)||alias||
           !native_photo::read(child.cloth+0x1F8,config)||!native_photo::read(config+0x3C,count)||count!=rig.count||
           !native_photo::read(child.cloth+0x7C8,selected)||selected>1||
           !native_photo::read(child.cloth+0x7B8+8*selected,wrapper)||!wrapper||
           !native_photo::read(wrapper,resource)||!resource||!native_photo::read(wrapper+0x10,offset)||offset||
           !native_photo::read(wrapper+0x24,extent)||extent!=count*sizeof(SkinMatrix)||
           !native_photo::read(wrapper+0x2C,stride)||stride!=4||
           !native_photo::read(child.cloth+0x698,context)||!native_photo::read(context+0x120,list_wrapper)||
           !native_photo::read(list_wrapper+8,list)||!list)return false;
        out={reinterpret_cast<ID3D12GraphicsCommandList *>(list),reinterpret_cast<ID3D12Resource *>(resource),0,extent};
        return true;
    }
    static bool wants_output(void *user,void *cloth)
    {
        const auto *scope=scope_;
        // Plain locks retain native simulation buffers. Only explicit palette
        // I/O needs the expensive output-resource guard. The owning callback
        // barrier keeps this state stable until its native work has returned.
        return scope&&scope->runtime==user&&scope->hold&&scope->cloth==reinterpret_cast<std::uintptr_t>(cloth)&&
            (scope->state->capture_needed||!scope->state->loaded_palette.matrices.empty());
    }
    static void after_output(void *user,void *cloth)
    {
        auto &runtime=*static_cast<Runtime *>(user);auto *scope=scope_;
        if(!wants_output(user,cloth))return;
        Exclusive guard(runtime.gate_);auto &state=*scope->state;
        if(state.status!=Status::locked||(!state.capture_needed&&state.loaded_palette.matrices.empty()))return;
        const unsigned index=runtime.find_cloth(scope->cloth);gpu::Buffer buffer;
        if(index==3||!runtime.output_buffer(index,buffer))
        {
            if(index<3)runtime.cancel_capture(index<2);
            if(!state.loaded_palette.matrices.empty()){runtime.unlock(state);scope->hold=false;}
            return;
        }
        if(!state.loaded_palette.matrices.empty())
        {
            const std::span<SkinMatrix> palette{state.upload.data(),state.loaded_palette.matrices.size()};
            if(!replay_rig_palette(state.loaded_palette,state.frame_object,state.frame_anchor,state.offset,palette)||
               !runtime.transfers_.restore(buffer,std::as_bytes(palette)))
            {runtime.unlock(state);scope->hold=false;return;}
        }
        if(state.capture_needed)
        {
            state.capture_ticket=runtime.transfers_.capture(buffer);
            if(!state.capture_ticket){runtime.cancel_capture(index<2);return;}
            state.capture_object=state.frame_object;state.capture_anchor=state.frame_anchor;state.capture_offset=state.offset;
            state.capture_needed=false;
        }
    }
    // Callers own gate_ exclusively. Lifecycle/placement changes wait for the
    // complete callback; no lock is held while native code or its jobs run.
    void drain()
    {while(in_flight_[0]||in_flight_[1]||in_flight_[2])SleepConditionVariableSRW(&completed_,&gate_,INFINITE,0);}
    void finish(unsigned index){in_flight_[index]=false;publish_work();WakeAllConditionVariable(&completed_);}
    // Called under gate_. With no requested/restore work the hot hooks bypass
    // all native memory reads and state locks, including ordinary gameplay.
    void publish_work()
    {
        bool pending=false;
        for(const auto &state:states_)pending|=state.requested||state.status==Status::releasing;
        callback_work_.store(pending,std::memory_order_release);
    }
    unsigned find_data(std::uintptr_t data)const
    {for(unsigned i=0;i<3;++i)if((inventory_.mask&(1u<<i))&&inventory_.children[i].data==data)return i;return 3;}
    unsigned find_cloth(std::uintptr_t cloth)const
    {for(unsigned i=0;i<3;++i)if((inventory_.mask&(1u<<i))&&inventory_.children[i].cloth==cloth)return i;return 3;}
    bool identity(unsigned index)const
    {
        const auto &child=inventory_.children[index];std::uintptr_t data=0,owner=0,parent=0,indirect=0,vtable=0,composite=0,cloth=0,hierarchy=0;
        std::uint32_t generation=0,parent_generation=0,count=0;
        return native_photo::read(child.process,vtable)&&vtable==base_+0x2BAF780&&
            native_photo::read(child.process+0xBC,generation)&&generation==child.generation&&
            native_photo::read(child.process+0x1A8,data)&&data==child.data&&
            native_photo::read(data+0x20,hierarchy)&&hierarchy==child.hierarchy&&
            native_photo::read(child.process+0x238,composite)&&native_photo::read(composite+8,owner)&&owner==child.process&&
            native_photo::read(composite+0x140,count)&&count==1&&native_photo::read(composite+0x148,cloth)&&cloth==child.cloth&&
            native_photo::read(child.cloth+0x540,owner)&&owner==child.process&&
            native_photo::read(child.process+0x4E0,indirect)&&native_photo::read(indirect+8,parent)&&parent==owner_.player&&
            native_photo::read(child.process+0x4E8,parent_generation)&&parent_generation==owner_.generation&&
            native_photo::read(parent+0xBC,generation)&&generation==parent_generation&&
            native_photo::read(parent+0x1A8,data)&&data==owner_.data;
    }
    bool read_resources(std::uintptr_t cloth,Resources &out)const
    {
        std::uint8_t gpu=0,entering=1,enabled=0;
        if(!native_photo::read(cloth+0x689,gpu)||gpu!=1||!native_photo::read(cloth+0x68C,entering)||entering||
           !native_photo::read(base_+0x3719E61,enabled)||enabled!=1||!native_photo::read(cloth+0x1F8,out.config)||!out.config)return false;
        constexpr std::array<std::uintptr_t,3> offsets{0x750,0x758,0x780};
        for(unsigned i=0;i<3;++i)
        {
            auto *record=out.records.data()+i*3;
            if(!native_photo::read(cloth+offsets[i],record[0])||!record[0]||
               !native_photo::read(record[0],record[1])||!record[1]||
               !native_photo::read(record[0]+0x18,record[2])||!record[2])return false;
        }
        return true;
    }
    static bool read_inputs(std::uintptr_t address,unsigned count,std::array<body_pose::JointParams,109> &out)
    {
        SIZE_T copied=0;const auto bytes=count*sizeof(out[0]);
        return count<=out.size()&&address>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(address),out.data(),bytes,&copied)&&copied==bytes;
    }
    static void frame_hook(const void *source,void *tag,void *destination)
    {
        auto &runtime=*instance_;auto *scope=scope_;
        if(!scope||scope->runtime!=&runtime||!scope->hold||reinterpret_cast<std::uintptr_t>(source)!=scope->cloth+0x200)
        {runtime.frame_(source,tag,destination);return;}
        Resources resources;
        if(!runtime.read_resources(scope->cloth,resources)||resources!=scope->state->resources)
        {
            // KickJob can change allocation/mode before uploading its frame.
            // Fresh buffers need the engine's reboot, never a stale shape lock.
            {Exclusive guard(runtime.gate_);runtime.invalidate(*scope->state);runtime.publish_work();}
            scope->hold=false;
            runtime.frame_(source,tag,destination);return;
        }
        alignas(16) std::array<std::byte,788> frame{};
        std::memcpy(frame.data(),source,frame.size());
        std::memcpy(frame.data()+192,scope->state->frame.data(),64);
        const std::uint32_t no_reboot=0;
        std::memcpy(frame.data()+760,&no_reboot,4);
        runtime.frame_(frame.data(),tag,destination);
    }
    SRWLOCK gate_=SRWLOCK_INIT;
    CONDITION_VARIABLE completed_=CONDITION_VARIABLE_INIT;std::array<bool,3> in_flight_{};
    std::atomic<std::uintptr_t> root_{0};std::uintptr_t base_=0;
    std::atomic<bool> callback_work_{false};
    cloth_pose::Owner owner_{};cloth_pose::NativeInventory inventory_{};
    Affine object_{};std::array<Affine,2> anchors_{};std::array<State,3> states_{};
    thumbnail_camera::Subject thumbnail_subject_{};bool thumbnail_requested_=false;
    bool installed_=false,available_=false,parent_valid_=false,needs_inventory_=false;
    std::array<bool,2> hidden_{};
    std::atomic<bool> visibility_work_{false};
    bool visibility_ready_=false;ULONGLONG next_visibility_attempt_=0;
    Upload frame_=nullptr;
    gpu::Transfers transfers_;gpu::NativeSubmission submission_{transfers_};gpu::NativeOutput output_;
    std::array<CaptureStatus,2> captures_{};std::array<ULONGLONG,2> capture_deadlines_{};
    inline static Runtime *instance_=nullptr;
    inline static thread_local Scope *scope_=nullptr;
    inline static thread_local bool inside_=false;
};
}
