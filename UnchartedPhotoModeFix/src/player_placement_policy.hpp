#pragma once
#include <cmath>
#include <cstdint>
namespace native_player_placement
{
struct alignas(16) Vec4 { float x=0,y=0,z=0,w=0; };
inline bool finite(Vec4 v)
{return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z)&&std::isfinite(v.w);}
enum class Status : std::uint8_t
{unavailable,idle,queued,dispatched,completed,cancelled,stale_owner,invalid_target,rejected,incomplete};
inline const char *status_text(Status value)
{
    switch(value)
    {
    case Status::idle:return "Ready to position Chloe.";
    case Status::queued:return "Updating Chloe and her attachments...";
    case Status::dispatched:return "Refreshing the character at the new position...";
    case Status::completed:return "Character position updated.";
    case Status::cancelled:return "Position update cancelled.";
    case Status::stale_owner:return "The character or Photo Mode session changed.";
    case Status::invalid_target:return "Enter finite position and rotation values.";
    case Status::rejected:return "Character refresh is busy or unavailable. Try again.";
    case Status::incomplete:return "The native character refresh did not complete.";
    default:return "Enter paused Photo Mode to position Chloe.";
    }
}
}
