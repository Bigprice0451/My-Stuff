#pragma once
#include <cstdint>
#include "../../UnchartedPhotoModeFix/src/waist_accessories.hpp"

namespace chloe_gear
{
// Engine attachment tags, not skeleton bone hashes. A new carried slot
// requires observed evidence; unknown attachments stay visible.
constexpr bool is_stowed_weapon_attachment(std::uint32_t tag)
{
    return tag == 0x555efb8dU || // gun_holster
           tag == 0x00ad047aU || // targSpineProp (Chapter 7 stowed rifle)
           tag == 0x754d9c3bU;   // Chapter 7 carried C4 attachment
}

constexpr bool is_stowed_tool_attachment(std::uint32_t tag)
{
    return tag == 0xaee463adU || tag == 0x9706055eU; // ropeAttach / flashlightAttach
}

constexpr bool is_stowed_piton_attachment(std::uint32_t tag)
{
    return tag == 0x7fe3861aU; // Observed piton-holstered attachment, Chapter 7.
}

constexpr bool is_hand_attachment(std::uint32_t tag)
{
    return tag == 0x61a48e01U || tag == 0xe446a2ceU; // rightHand / leftHand
}

// Called only after verifying the player's weapon ownership and entity type.
// Photo Mode is checked every native visibility update, so exit restores the
// engine's own mask even if the saved preference remains enabled.
constexpr bool hide_inventory_item(std::uint32_t tag, bool weapon, waist_accessories::Mask hidden,
                                   bool hide_holstered, bool hide_held_in_photo, bool photo_mode)
{
    return ((hidden&waist_accessories::grappling_hook) && tag==0xaee463adU) ||
           ((hidden&waist_accessories::flashlight) && tag==0x9706055eU) ||
           (weapon && hide_holstered && is_stowed_weapon_attachment(tag)) ||
           (weapon && hide_held_in_photo && photo_mode && is_hand_attachment(tag));
}
}
