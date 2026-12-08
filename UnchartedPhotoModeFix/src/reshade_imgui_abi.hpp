#pragma once
#include <bit>

// ReShade's ImGui function table is built with the MSVC C++ ABI. LLVM-MinGW
// treats ImVec2 (which has user constructors) differently when returning its
// eight bytes: the host supplies an output pointer, whereas an ordinary MinGW
// call expects RAX. References and scalar returns do not have this mismatch.
// Keep this narrow bridge for every by-value vector call used by the addon.
// See RESHADE-IMGUI-ABI.md and the separately MSVC-targeted test DLL.
namespace reshade_imgui_abi
{
static_assert(IMGUI_VERSION_NUM == 19250 && sizeof(ImVec2) == 8);

inline ImVec2 vector_result(ImVec2 (*function)())
{
#if defined(__MINGW32__)
    ImVec2 value;
    using NativeReturn = ImVec2 *(*)(ImVec2 *);
    std::bit_cast<NativeReturn>(function)(&value);
    return value;
#else
    return function();
#endif
}

inline ImVec2 window_position()
{ return vector_result(imgui_function_table_instance()->GetWindowPos); }

inline ImVec2 window_size()
{ return vector_result(imgui_function_table_instance()->GetWindowSize); }

inline ImVec2 content_region_available()
{ return vector_result(imgui_function_table_instance()->GetContentRegionAvail); }
}
