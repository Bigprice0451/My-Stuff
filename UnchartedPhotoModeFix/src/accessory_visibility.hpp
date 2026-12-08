#pragma once
#include <cstdint>

// Shared C ABI between Photo Studio and Chloe Gear. The Gear add-on alone owns
// the native visibility hook; Photo Studio supplies an owner-checked predicate.
// A scalar ABI avoids compiler-specific aggregate calling conventions.
namespace accessory::visibility
{
using Filter = bool (*)(std::uintptr_t visual);
using Register = bool (*)(std::uint32_t version, Filter filter);
inline constexpr std::uint32_t version = 1;
inline constexpr char registration_export[] = "UnchartedChloeGear_RegisterAccessoryVisibilityV1";
}
