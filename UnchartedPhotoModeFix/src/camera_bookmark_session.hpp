#pragma once

#include "camera_bookmarks.hpp"
#include <limits>
#include <mutex>
#include <optional>

namespace camera_bookmarks
{
// The render/UI thread owns Store. Native camera updates never touch the disk
// or its containers: only copied, epoch-checked commands cross this boundary.
class Session
{
public:
    struct Context
    {
        std::string level_key;
        std::uintptr_t manager = 0, level_set = 0, name = 0;
        std::uint32_t name_id = 0;
        std::int32_t stage = -1;
        bool operator==(const Context &) const = default;
        bool valid() const { return !level_key.empty() && manager && level_set && name; }
    };
    struct Snapshot
    {
        bool available = false, has_camera = false, lens_settled = false;
        std::uint64_t epoch = 1, gaze_id = 0, last_restored_id = 0;
        int restore_status = 0; // 0 idle, 1 queued, 2 applied, -1 rejected.
        Context context;
        Transform camera{};
        std::string gaze_name;
        bool separate_eyes=false;
        std::uint64_t right_gaze_id=0;
        std::string right_gaze_name;
    };

    void observe(bool available, const Context &context)
    {
        std::lock_guard lock(gate_);
        observe_locked(available, context);
    }
    Snapshot snapshot() const
    {
        std::lock_guard lock(gate_);
        return state_;
    }
    bool request_restore(const View &view, std::uint64_t epoch)
    {
        std::lock_guard lock(gate_);
        if (!accepts(view, epoch)) return false;
        pending_ = view; // Last explicit selection wins when skimming the list.
        state_.restore_status = 1;
        return true;
    }

    // Called on the camera update thread with a freshly read native context.
    // The caller validates the native lens before committing position/rotation.
    // A failed apply consumes the command and leaves the whole view unchanged.
    template<class Apply>
    bool apply_pending(bool available, const Context &context, Apply &&apply)
    {
        std::lock_guard lock(gate_);
        observe_locked(available, context);
        if (!state_.available || !pending_) return false;
        View requested = std::move(*pending_);
        pending_.reset();
        if (!apply(requested.transform)) { state_.restore_status = -1; return false; }
        state_.last_restored_id = requested.id;
        state_.restore_status = 2;
        return true;
    }
    void publish(const Context &context, const Transform &camera, bool lens_settled = true)
    {
        std::lock_guard lock(gate_);
        if (state_.available && state_.context == context)
        {
            state_.has_camera = valid_transform(camera);
            state_.lens_settled = state_.has_camera && lens_settled;
            if (!state_.has_camera) return;
            state_.camera = camera;
        }
    }
    bool choose_gaze(const std::optional<View> &view, std::uint64_t epoch,unsigned eye=0)
    {
        std::lock_guard lock(gate_);
        if (eye>1||(eye==1&&!state_.separate_eyes)||!state_.available || state_.epoch != epoch ||
            (view && !accepts(*view, epoch))) return false;
        if(eye==0)
        {
            gaze_ = view;state_.gaze_id = view ? view->id : 0;
            state_.gaze_name = view ? view->name : std::string{};
        }
        if(eye==1||!state_.separate_eyes)
        {
            right_gaze_=view;state_.right_gaze_id=view?view->id:0;
            state_.right_gaze_name=view?view->name:std::string{};
        }
        return true;
    }
    bool separate_eyes(bool enabled,std::uint64_t epoch)
    {
        std::lock_guard lock(gate_);
        if(!state_.available||state_.epoch!=epoch)return false;
        if(state_.separate_eyes!=enabled)
        {
            state_.separate_eyes=enabled;right_gaze_=gaze_;
            state_.right_gaze_id=state_.gaze_id;state_.right_gaze_name=state_.gaze_name;
        }
        return true;
    }
    std::array<std::array<float,3>,2> gaze_positions(const std::array<float,3> &moving_camera) const
    {
        std::lock_guard lock(gate_);
        const auto left=state_.available&&gaze_?gaze_->transform.position:moving_camera;
        const auto right=state_.available&&state_.separate_eyes&&right_gaze_?right_gaze_->transform.position:moving_camera;
        return {left,state_.separate_eyes?right:left};
    }
    std::array<float,3> gaze_position(const std::array<float,3> &moving_camera) const
    {
        std::lock_guard lock(gate_);
        return state_.available && gaze_ ? gaze_->transform.position : moving_camera;
    }
    // Editing/deleting a saved view also updates its copied gaze/restore target.
    // This is called only after Store reports successful durable persistence.
    void changed_view(std::uint64_t id, const std::optional<View> &view)
    {
        std::lock_guard lock(gate_);
        const bool usable = view && view->level_key == state_.context.level_key && valid_transform(view->transform);
        if (pending_ && pending_->id == id)
        {
            pending_ = usable ? view : std::nullopt;
            if (!pending_) state_.restore_status = 0;
        }
        if (gaze_ && gaze_->id == id)
        {
            gaze_ = usable ? view : std::nullopt;
            state_.gaze_id = gaze_ ? gaze_->id : 0;
            state_.gaze_name = gaze_ ? gaze_->name : std::string{};
        }
        if(right_gaze_&&right_gaze_->id==id)
        {
            right_gaze_=usable?view:std::nullopt;
            state_.right_gaze_id=right_gaze_?right_gaze_->id:0;
            state_.right_gaze_name=right_gaze_?right_gaze_->name:std::string{};
        }
    }
    void reloaded()
    {
        std::lock_guard lock(gate_);
        pending_.reset();
        state_.restore_status = 0;
        if (state_.epoch < std::numeric_limits<std::uint64_t>::max()) ++state_.epoch;
    }
private:
    bool accepts(const View &view, std::uint64_t epoch) const
    {
        return state_.available && state_.has_camera && state_.epoch == epoch &&
            epoch != std::numeric_limits<std::uint64_t>::max() && view.id &&
            view.level_key == state_.context.level_key && valid_transform(view.transform);
    }
    void observe_locked(bool available, const Context &context)
    {
        available = available && context.valid();
        const Context next = available ? context : Context{};
        if (state_.available == available && state_.context == next) return;
        auto epoch = state_.epoch;
        if (epoch < std::numeric_limits<std::uint64_t>::max()) ++epoch;
        state_ = {};
        state_.epoch = epoch;
        state_.available = available;
        state_.context = next;
        pending_.reset();
        gaze_.reset();
        right_gaze_.reset();
    }
    mutable std::mutex gate_;
    Snapshot state_;
    std::optional<View> pending_, gaze_,right_gaze_;
};
}
