#pragma once

#include <cstdint>

namespace upscaler_policy
{
enum class Selection : int
{
    automatic = 0,
    nvidia_dlaa = 1,
    amd_fsr_native = 2,
    amd_fsr31_native = 3
};

inline constexpr std::uint32_t nvidia_vendor = 0x10DE;
inline constexpr std::uint32_t amd_vendor = 0x1002;

inline Selection detect(std::uint32_t vendor_id)
{
    if (vendor_id == nvidia_vendor) return Selection::nvidia_dlaa;
    if (vendor_id == amd_vendor) return Selection::amd_fsr_native;
    return Selection::automatic;
}

inline Selection effective(Selection requested, Selection detected)
{
    return requested == Selection::automatic ? detected : requested;
}

inline const char *label(Selection selection)
{
    switch (selection)
    {
    case Selection::nvidia_dlaa: return "NVIDIA DLSS / DLAA - preset K";
    case Selection::amd_fsr_native: return "AMD FSR 4/3.1 - automatic";
    case Selection::amd_fsr31_native: return "AMD FSR 3.1 - FSR 4 disabled";
    default: return "Automatic - detect the render GPU once";
    }
}
} // namespace upscaler_policy
