#pragma once
#include <cstdint>

namespace pose_editor
{
// Sample every overlay frame, including when markers are hidden or the editor
// is unavailable. A key pressed while typing must never become a deferred undo.
class UndoShortcut
{
public:
    bool update(bool control,bool z,bool other_modifier,bool allowed,std::uint64_t focus)
    {
        const bool pressed=initialized_ && focus==focus_ && z && !z_down_;
        initialized_=true;focus_=focus;z_down_=z;
        return pressed && control && !other_modifier && allowed;
    }
private:
    bool initialized_=false,z_down_=false;
    std::uint64_t focus_=0;
};
}
