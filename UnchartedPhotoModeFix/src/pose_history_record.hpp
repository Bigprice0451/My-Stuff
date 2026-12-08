#pragma once
#include "diagnostic_history.hpp"
#include "pose_editor_store.hpp"

namespace diagnostic_history
{
// Reuse the pose store's lossless, versioned representation. A maintainer can
// extract this field with read_pose_history.py without reverse-engineering a
// second format. This does not insert diagnostic records in the user's library.
inline std::string pose_fields(const pose_editor::Record &pose)
{
    return "\"name\":"+quote(pose.name)+",\"source_id\":"+quote(pose.source.id)+
        ",\"custom\":"+(pose.custom?"true":"false")+",\"pose_record\":"+
        quote(pose_editor::storage_detail::encode({pose_editor::StoredPose{1,pose}},2));
}
}
