#pragma once
#include "native_face_capture.hpp"

namespace native_face
{
// Copied identity only: never hold an animation/gaze gate across GPU or disk
// work. This guards a current-view thumbnail against observed session changes;
// it does not identify a GPU-rendered frame with a native animation job frame.
struct ThumbnailGuard
{
    std::uint32_t epoch=0,gaze_epoch=0;
    std::uint64_t request=0,gaze_applied=0;

    template<class ExpressionView,class GazeView>
    bool same_session(const ExpressionView &expression,const GazeView &gaze) const
    {
        return epoch && request && expression.frozen && expression.epoch==epoch &&
            expression.selected<0 && !expression.native_saved_id && !gaze.enabled &&
            gaze.epoch==gaze_epoch && gaze.applied==gaze_applied;
    }
    bool matches_request(const Status &capture) const
    {return epoch && request && capture.epoch==epoch && capture.request_id==request;}
    bool native_complete(const Status &capture) const
    {
        return matches_request(capture) && capture.can_save() && capture.expression_index<0 &&
            !capture.native_saved_id;
    }
    bool same_completed_capture(const Status &before,const Status &after) const
    {
        return native_complete(before) && native_complete(after) &&
            before.update_serial==after.update_serial && before.frame_key==after.frame_key;
    }
};
}
