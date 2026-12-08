#pragma once
#include "body_pose_runtime.hpp"
#include "cinematic_rewind_coordinator.hpp"

namespace cinematic_rewind_attachments
{
// Stateless binding between the coordinator and the existing body/cloth owners.
// The copied body identity is historical evidence only; cloth performs fresh
// generation, inventory and frozen-clock validation after the release barrier.
inline bool arm(const body_pose::Runtime::OwnerSnapshot &owner,
                cloth_pose::Runtime &cloth, void *seek_client,
                const cinematic_rewind::SeekRequest &request, void (*release_overrides)(),
                bool (*publication_allowed)())
{
    if(!seek_client||!release_overrides||!request.photo_epoch||!request.serial||!request.actor_count||
       request.actor_count>request.actors.size()||!owner.indirect||!owner.player||
       !owner.animation||!owner.data||!owner.hierarchy||!owner.generation)return false;
    const native_character_refresh::Identity identity{
        owner.indirect,owner.player,owner.animation,owner.data,owner.generation};
    unsigned matches=0;
    for(std::size_t i=0;i<request.actor_count;++i)matches+=request.actors[i]==identity;
    if(matches!=1)return false;
    if(publication_allowed && !publication_allowed())return false;
    release_overrides();
    // All native base-cache restoration finishes before cloth copies the
    // pre-seek parent/child anchor baseline. No body pose index is fabricated.
    return cloth.arm_native_seek({owner.player,owner.data,owner.hierarchy,owner.generation},
        seek_client,request.photo_epoch,request.serial,publication_allowed);
}

inline cinematic_rewind::AttachmentState poll(cloth_pose::Runtime &cloth,
                                              const cinematic_rewind::SeekRequest &request)
{
    cloth.finish_native_seek(request.photo_epoch,request.serial);
    // Incomplete capture still needs a status poll: it owns the bounded timeout
    // and current collider/reset checks. Ready has one authoritative owner.
    const auto status=cloth.native_seek_status();
    if(status.epoch!=request.photo_epoch||status.serial!=request.serial)
        return cinematic_rewind::AttachmentState::failed;
    switch(status.state)
    {
    case cloth_pose::Runtime::NativeSeekState::pending:return cinematic_rewind::AttachmentState::pending;
    case cloth_pose::Runtime::NativeSeekState::ready:return cinematic_rewind::AttachmentState::ready;
    default:return cinematic_rewind::AttachmentState::failed;
    }
}

inline void cancel(cloth_pose::Runtime &cloth,std::uint64_t epoch,std::uint64_t serial)
{
    const auto status=cloth.native_seek_status();
    if(status.epoch==epoch&&status.serial==serial)cloth.cancel_native_seek();
}
}
