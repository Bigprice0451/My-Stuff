#pragma once

// Explicit, bounded observation only. This component does not call the engine,
// apply a pose, touch a file, or own another hook. Runtime supplies observations
// inside the existing complete-consumer gate. UI receives values, never pointers.
#include "expression_pose_data.hpp"
#include <atomic>
#include <chrono>
#include <algorithm>
#include <limits>
#include <mutex>
#include <optional>

namespace native_face
{
inline constexpr std::uint32_t required_segments=0x79;
inline constexpr std::size_t owned_count=296;
inline constexpr char game_sha256[]="d6aeafb1ad7ec428cc0b4849fd45b0dfb1349e00142b7911d63b407aa4c1a73a";
inline constexpr char source_version[]="chloe-native-face-1";
struct Slot {std::uint16_t segment,local,input,named;};
inline constexpr auto owned_slots=[] {
        std::array<Slot,owned_count> value{};std::size_t out=0;
        for(std::uint16_t segment=0;segment<8;++segment)
        {
            const auto &group=expression_pose::layout::segments[segment];
            for(std::uint16_t local=0;local<group.direct_count;++local)
            {
                // MSB-first bit numbering in little-endian64-bit words.
                const auto bit=63-local%64;
                const auto byte=group.valid_block*16+(local/64)*8+bit/8;
                if(expression_pose::layout::allowed_face_mask[byte]&(1u<<(bit%8)))
                    value.at(out++)={segment,local,static_cast<std::uint16_t>(group.direct_start+local),
                        static_cast<std::uint16_t>(group.named_start+local)};
            }
        }
        if(out!=owned_count)throw "Generated face ownership count changed";
        return value;
}();
inline constexpr const auto &slots(){return owned_slots;}
// These are only the24 native facial material inputs. Pupil0 and neck17/18
// remain separate owners. Recording a value is not permission to apply it.
inline constexpr std::array<std::uint16_t,24> control_inputs{
    1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,19,20,21,22,23,24,25,26};
using Joint=body_pose::JointParams;
struct Solved {float values[16]{};};
struct Fingerprint
{
    std::uint32_t hierarchy_id=expression_pose::layout::hierarchy_id;
    std::array<std::uint8_t,32> bind_sha256{};
    bool operator==(const Fingerprint &) const=default;
};
struct Recipe
{
    Fingerprint fingerprint{};
    std::array<Joint,owned_count> joints{};
    std::array<float,control_inputs.size()> material_controls{};
};
enum class State : std::uint8_t { idle,queued,collecting,complete,partial,invalidated,invalid_data };
enum class CaptureFailure : std::uint8_t
{none,input_read,rig_fingerprint,material_read,frame_identity,segment_count,native_joint,expression_joint,solved,head,material_value,duplicate_segment};
inline const char *capture_failure_text(CaptureFailure reason)
{
    switch(reason)
    {
    case CaptureFailure::none:return "The full face did not finish updating during capture.";
    case CaptureFailure::input_read:return "The native face input could not be read safely.";
    case CaptureFailure::rig_fingerprint:return "The current face rig could not be verified.";
    case CaptureFailure::material_read:return "The native facial material controls could not be read.";
    case CaptureFailure::frame_identity:return "The face output could not be matched to this frozen frame.";
    case CaptureFailure::segment_count:return "The native face segment has an unexpected joint count.";
    case CaptureFailure::native_joint:return "A native facial joint contains invalid transform data.";
    case CaptureFailure::expression_joint:return "An expression joint contains invalid transform data.";
    case CaptureFailure::solved:return "The evaluated face output could not be read or validated.";
    case CaptureFailure::head:return "The evaluated head anchor contains invalid transform data.";
    case CaptureFailure::material_value:return "A facial material control contains an invalid value.";
    case CaptureFailure::duplicate_segment:return "A face segment was updated twice during the capture.";
    }
    return "The native face capture could not be verified.";
}
struct Status
{
    State state=State::idle;
    std::uint32_t epoch=0,segments=0;
    std::uint64_t request_id=0,update_serial=0;
    int expression_index=-1;
    std::uint64_t frame_key=0; // Native output-cache base shared by both job phases.
    std::uint64_t native_saved_id=0; // Selected saved recipe; zero means no saved override.
    CaptureFailure failure=CaptureFailure::none;
    std::uint16_t failure_segment=65535,failure_input=65535;
    bool can_save() const {return state==State::complete && segments==required_segments && frame_key;}
};
struct Snapshot
{
    Status status{};
    Recipe native{}; // Exact original direct values before expression/gaze.
    Recipe expression{}; // Selected expression input before optional gaze.
    std::array<Solved,owned_count> final_solved{}; // After all hierarchy stages.
    Solved final_head{}; // Diagnostic anchor only, never a replayed head pose.
};
// One segment observation. At most88 owned face joints occupy any group;
// segment0 owns only2eyes. Root/head/body inputs are never copied into recipes.
struct Observation
{
    std::uint16_t segment=0,count=0;
    std::uint64_t frame_key=0;
    std::array<Joint,88> native{},expression{};
    std::array<Solved,88> solved{};
    std::array<float,control_inputs.size()> controls{};
    Solved head{};
    Fingerprint fingerprint{};
};
inline bool valid_joint(const Joint &joint)
{
    for(float value:joint.values)if(!std::isfinite(value)||std::abs(value)>100000)return false;
    const auto &v=joint.values;
    const double norm=double(v[4])*v[4]+double(v[5])*v[5]+double(v[6])*v[6]+double(v[7])*v[7];
    return norm>1e-8 && norm<16 && v[0]>0 && v[1]>0 && v[2]>0;
}
inline bool valid_solved(const Solved &value)
{
    for(float number:value.values)if(!std::isfinite(number)||std::abs(number)>100000)return false;
    return true;
}
inline bool valid_fingerprint(const Fingerprint &fingerprint)
{
    return fingerprint.hierarchy_id==expression_pose::layout::hierarchy_id &&
        std::any_of(fingerprint.bind_sha256.begin(),fingerprint.bind_sha256.end(),[](auto byte){return byte!=0;});
}
inline bool valid_recipe(const Recipe &recipe)
{
    if(!valid_fingerprint(recipe.fingerprint))return false;
    for(const auto &joint:recipe.joints)if(!valid_joint(joint))return false;
    for(float value:recipe.material_controls)if(!std::isfinite(value)||std::abs(value)>100000)return false;
    return true;
}

class Capture
{
public:
    // UI intent. Last explicit capture replaces an unfinished request. Existing
    // immutable copies held by UI remain valid; no game memory is referenced.
    bool request(std::uint32_t epoch)
    {
        std::lock_guard lock(gate_);
        if(!available_||epoch!=epoch_||next_id_==std::numeric_limits<std::uint64_t>::max())return false;
        pending_id_=next_id_++;pending_epoch_=epoch;
        status_={State::queued,epoch,0,pending_id_,serial_,-1};
        return true;
    }
    // Photo updates and deferred facial workers have different boundaries.
    // Keep listening across Photo updates, but join only the matching native
    // cache frame. The last required worker publishes completion immediately.
    // A missing LOD still expires; it is never filled from a different frame.
    void update(bool available,std::uint32_t epoch,int expression_index,std::uint64_t native_saved_id=0,
                std::chrono::steady_clock::time_point now=std::chrono::steady_clock::now())
    {
        std::lock_guard lock(gate_);
        if(serial_==std::numeric_limits<std::uint64_t>::max()){fail_locked();return;}
        ++serial_;
        const bool changed=epoch!=epoch_;
        const bool changed_selection=!pending_id_&&active_.load(std::memory_order_relaxed)&&
            (working_.status.expression_index!=expression_index||working_.status.native_saved_id!=native_saved_id);
        if(!available||changed||changed_selection)
        {
            pending_id_=0;active_.store(false,std::memory_order_release);
            if(status_.state!=State::idle)status_.state=State::invalidated;
            result_.reset();
        }
        else if(active_.load(std::memory_order_relaxed)&&now>=deadline_)
        {
            working_.status.state=working_.status.segments==required_segments ? State::complete : State::partial;
            result_=working_;status_=working_.status;active_.store(false,std::memory_order_release);
        }
        available_=available;epoch_=epoch;
        if(available && pending_id_ && pending_epoch_==epoch)
        {
            working_={};working_.status={State::collecting,epoch,0,pending_id_,serial_,expression_index};
            working_.status.native_saved_id=native_saved_id;
            deadline_=now+std::chrono::seconds(3);
            status_=working_.status;pending_id_=0;result_.reset();
            active_.store(true,std::memory_order_release);
        }
    }
    void invalidate()
    {
        std::lock_guard lock(gate_);available_=false;pending_id_=0;
        active_.store(false,std::memory_order_release);result_.reset();
        if(status_.state!=State::idle)status_.state=State::invalidated;
    }
    bool active() const {return active_.load(std::memory_order_acquire);}
    Status status() const {std::lock_guard lock(gate_);return status_;}
    std::optional<Snapshot> snapshot() const {std::lock_guard lock(gate_);return result_;}

    // Completion is recorded only after the native evaluator returns and all
    // final solved values have been read. A bad observation cancels the request.
    void observe(const Observation &observation,std::uint32_t epoch)
    {
        std::lock_guard lock(gate_);
        if(!active_.load(std::memory_order_relaxed)||epoch!=epoch_)return;
        std::size_t expected=0;
        for(const auto &slot:slots())expected+=slot.segment==observation.segment;
        const auto fail=[&](CaptureFailure reason,std::uint16_t input=65535){fail_locked(reason,observation.segment,input);};
        if(!expected||observation.count!=expected){fail(CaptureFailure::segment_count);return;}
        if(!observation.frame_key){fail(CaptureFailure::frame_identity);return;}
        std::size_t offset=0;
        for(const auto &slot:slots())if(slot.segment==observation.segment)
        {
            if(!valid_joint(observation.native[offset])){fail(CaptureFailure::native_joint,slot.input);return;}
            if(!valid_joint(observation.expression[offset])){fail(CaptureFailure::expression_joint,slot.input);return;}
            if(!valid_solved(observation.solved[offset])){fail(CaptureFailure::solved,slot.input);return;}
            ++offset;
        }
        if(observation.segment==0)
        {
            if(!valid_fingerprint(observation.fingerprint)){fail(CaptureFailure::rig_fingerprint);return;}
            if(!valid_solved(observation.head)){fail(CaptureFailure::head,44);return;}
            for(float value:observation.controls)if(!std::isfinite(value)||std::abs(value)>=100000)
            {fail(CaptureFailure::material_value);return;}
        }
        if(observation.segment==0)
        {
            // The newest base invalidates older detail groups. This mirrors the
            // native parent-before-child segment dependency, not a timing guess.
            working_.status.segments=0;
            working_.status.frame_key=observation.frame_key;
            working_.native.fingerprint=working_.expression.fingerprint=observation.fingerprint;
            working_.native.material_controls=working_.expression.material_controls=observation.controls;
            working_.final_head=observation.head;
        }
        else if(!(working_.status.segments&1)||observation.frame_key!=working_.status.frame_key)return;
        if(working_.status.segments&(1u<<observation.segment)){fail(CaptureFailure::duplicate_segment);return;}
        std::size_t local=0;
        for(std::size_t i=0;i<slots().size();++i)if(slots()[i].segment==observation.segment)
        {
            working_.native.joints[i]=observation.native[local];
            working_.expression.joints[i]=observation.expression[local];
            working_.final_solved[i]=observation.solved[local++];
        }
        working_.status.segments|=1u<<observation.segment;status_=working_.status;
        if(working_.status.segments==required_segments)
        {
            working_.status.state=State::complete;result_=working_;status_=working_.status;
            active_.store(false,std::memory_order_release);
        }
    }
    void reject(std::uint32_t epoch,CaptureFailure reason=CaptureFailure::input_read,std::uint16_t segment=65535)
    {std::lock_guard lock(gate_);if(active_.load()&&epoch==epoch_)fail_locked(reason,segment);}
private:
    void fail_locked(CaptureFailure reason=CaptureFailure::none,std::uint16_t segment=65535,std::uint16_t input=65535)
    {
        status_=working_.status;status_.state=State::invalid_data;
        status_.failure=reason;status_.failure_segment=segment;status_.failure_input=input;
        active_.store(false,std::memory_order_release);result_.reset();
    }
    mutable std::mutex gate_;
    std::atomic<bool> active_{false};
    bool available_=false;
    std::uint32_t epoch_=0,pending_epoch_=0;
    std::uint64_t next_id_=1,pending_id_=0,serial_=0;
    std::chrono::steady_clock::time_point deadline_{};
    Status status_{};
    Snapshot working_{};
    std::optional<Snapshot> result_;
};
}
