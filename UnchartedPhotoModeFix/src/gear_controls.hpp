#pragma once
#include <windows.h>
#include <cstdint>

namespace chloe_gear::controls
{
// Gear owns the settings and rendering policy. Both ReShade panels call the
// same controls, avoiding separate INI state or a second visibility hook.
using Draw = void (*)(std::uint32_t);
constexpr std::uint32_t version = 1;
inline void draw()
{
    static Draw draw_controls = nullptr;
    if (!draw_controls)
    {
        const auto module = GetModuleHandleW(L"UnchartedChloeGear.addon64");
        if (module)
        {
            const auto candidate = reinterpret_cast<Draw>(GetProcAddress(module, "UnchartedChloeGear_DrawControlsV1"));
            HMODULE pinned = nullptr;
            if (candidate && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                                 reinterpret_cast<LPCWSTR>(candidate), &pinned))
                draw_controls = candidate;
        }
    }
    if (draw_controls)
        draw_controls(version);
    else
        ImGui::TextWrapped("Equipment controls need the matching Chloe Equipment Visibility add-on.");
}
}
