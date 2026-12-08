// Experimental, hash-pinned UI adapter, NOT a public RenoDX API.
// During a synchronous call to the original panel only, replace its private
// ImGui table pointer with a local copy. Restore it before returning. Slider
// pointers are callback-local; never retain them or write NR globals by offset.
#pragma once
// Adapted from DLSS5 Swapper (MIT), copyright 2026 Rakan Alkhaldi.
// Full license and pinned provenance: ../DLSS5-INTEGRATION.md.
#include "dlss5_binary.hpp"
#include <array>
#include <cmath>
#include <string>
#include <vector>
#include <cstring>
#include <mutex>
namespace dlss5_backend {
struct field {
    const char *label; uint32_t kind;
    const char *setting_id;
    float value = 0, min = 0, max = 1, requested = 0;
    bool seen = false, writable = false, pending = false, confirming = false;
    std::vector<std::string> options;
    field(const char *name,uint32_t type,const char *id = nullptr):label(name),kind(type),setting_id(id) {}
};
// Append-only order: existing Custom Control00..14 remain readable.
enum control_id : size_t {
    structure, broad_tone, enable, character_mask, skin_structure, intensity,
    local_tone, diffuse_white, motion_x, motion_y, ui_correction, retired_upscaling,
    model_preset, style, depth, hook_point, detail_stability, adjust_look, edit_strength,
    brighten, darken, colour, hue, shadows, midtones, highlights, max_brighten,
    max_darken, max_colour, fine_detail, detail_radius, halo_dark, halo_bright,
    stabilize, stabilize_ms, stabilize_detail, passes, resolution_mode,
    resolution_scale, upsampling, skin_independent, dark_pedestal, codec,
    source_encoding, linear_nits, source_primaries, pq_calibration, paper_white,
    hdr_transfer, color_strength, chroma_clamp, neural_transfer, highlight_guard,
    chroma_guard, feed, governor, governor_attack, governor_release, cut_aware,
    chained_history, count
};
struct controls;
inline thread_local controls *current = nullptr;
inline std::mutex invocation;
struct controls {
    bool enabled = true, active = false;
    std::string reason = "Bridge is off";
    HMODULE checked = nullptr;
    bool valid = false;
    const imgui_function_table *original = nullptr;
    unsigned disabled = 0;
    std::vector<bool> disabled_stack;
    std::vector<std::string> id_stack;
    static constexpr size_t field_count = control_id::count;
    std::array<field, field_count> fields = {{
        {"Structure Intensity", 0},
        {"Large-scale tone", 0},
        {"Enable DLSS Neural Rendering", 1},
        {"Automatic / Character Mask", 1},
        {"Character/Skin Structure", 0},
        {"Overall Intensity", 0},
        {"Local Tone Intensity", 0},
        {"Diffuse White (nits)", 0},
        {"Motion Scale X Multiplier", 0},
        {"Motion Scale Y Multiplier", 0},
        {"NR UI Correction", 1},
        {"Retired v4.7 upscaling", 1},
        {"NR Preset", 4},
        {"NR Style", 4},
        {"Depth Convention", 4},
        {"NR Hook Point", 4},
        {"Detail stability", 4},
        {"Adjust NR's look", 1},
        {"Edit strength", 0},
        {"Brightening", 0},
        {"Darkening", 0},
        {"Colour", 0},
        {"Hue shift", 0},
        {"Shadows", 0},
        {"Midtones", 0},
        {"Highlights", 0},
        {"Max brightening", 0},
        {"Max darkening", 0},
        {"Max colour change", 0},
        {"Fine detail", 0},
        {"Detail radius", 0},
        {"Halo suppression", 0},
        {"Halo next to dark objects", 0},
        {"Stabilize", 4},
        {"Stabilize time", 0},
        {"Stabilize detail", 1},
        {"NR Passes (stack)", 4},
        {"Resolution mode", 4},
        {"Resolution scale", 0},
        {"Upsampling", 4},
        {"Skin Independent of Structure", 1},
        {"Dark pedestal removal", 4},
        {"NR Codec", 4},
        {"Source Encoding", 4},
        {"Linear Unit (nits)", 0},
        {"Source Primaries", 4},
        {"PQ Calibration", 0},
        {"Scene Paper-White Scale", 0},
        {"HDR Transfer Strength", 0, "NRTransferStrength"},
        {"Color Strength", 0, "NRColorStrength"},
        {"Chroma clamp (stops)", 0},
        {"Neural transfer", 4},
        {"Style highlight guard (stops)", 0},
        {"Neural-floor chroma guard", 1},
        {"NR feed", 4},
        {"Normalization Governor", 4},
        {"Governor attack (stops/s)", 0},
        {"Governor release (stops/s)", 0},
        {"Hold through black, re-prime on cuts", 1},
        {"Chained temporal history", 1}
    }};
    void clear() { active = false; for (auto &f : fields) { f.seen = f.pending = f.confirming = false; } }
    bool request(size_t index, float value) {
        if (!active || index >= fields.size() || !std::isfinite(value)) return false;
        auto &f = fields[index];
        if (!f.seen || value < f.min || value > f.max ||
            (f.kind != 0 && std::floor(value) != value)) return false;
        f.requested = value; f.pending = true; return true;
    }
    bool matches(const field &f, const char *label, uint32_t kind) const {
        // Stacked passes repeat these labels. Match the backend's setting ID
        // too, so an edit of the primary HDR bridge cannot modify pass 2..4.
        return f.kind == kind && strcmp(f.label, label) == 0 &&
            (!f.setting_id || (!id_stack.empty() && id_stack.back() == f.setting_id));
    }
    bool visit(const char *label, uint32_t kind, float &value, float lo, float hi) {
        for (auto &f : fields) if (matches(f, label, kind)) {
            if (!std::isfinite(value) || !std::isfinite(lo) || !std::isfinite(hi) || lo >= hi) return false;
            f.seen = true; f.writable = disabled == 0; f.min = lo; f.max = hi; f.value = value;
            if (f.confirming) {
                if (std::abs(value - f.requested) < .0001f) {
                    // Confirm using the backend's own next callback, not our request.
                    f.value = value;
                }
                f.confirming = false;
            }
            if (f.pending && !disabled) {
                f.pending = false;
                if (f.requested < lo || f.requested > hi) return false;
                value = f.requested; f.confirming = true; return true;
            }
            return false;
        }
        return false;
    }
    static bool slider(const char *label, float *v, float lo, float hi, const char *, ImGuiSliderFlags) {
        auto &s = *current;
        return s.visit(label, 0, *v, lo, hi); // Hidden evaluation must never react to user mouse input.
    }
    static bool checkbox(const char *label, bool *v) {
        // The legacy view has named, stable controls. Ask the backend's own
        // checkbox to select it; never modify its globals by offset.
        if (strcmp(label,"Developer view###developer_view")==0) {
            if (!*v) { *v=true; return true; }
            return false;
        }
        float value = *v ? 1.f : 0.f;
        if (!current->visit(label, 1, value, 0, 1)) return false;
        *v = value != 0; return true;
    }
    static bool button(const char *, const ImVec2 &) { return false; }
    static bool small_button(const char *) { return false; }
    static bool invisible(const char *, const ImVec2 &, ImGuiButtonFlags) { return false; }
    static bool combo(const char *label, int *v, const char *const items[], int count, int) {
        if (count < 2 || count > 16 || *v < 0 || *v >= count) return false;
        for (auto &f : current->fields) if (current->matches(f, label, 4)) {
            std::vector<std::string> names;
            for (int i = 0; i < count; ++i) {
                if (!items[i] || strnlen(items[i], 129) > 128) return false;
                names.emplace_back(items[i]);
            }
            f.options = std::move(names);
            float value = static_cast<float>(*v);
            if (!current->visit(label, 4, value, 0, static_cast<float>(count - 1))) return false;
            *v = static_cast<int>(value); return true;
        }
        return false;
    }
    static bool combo2(const char *label, int *v, const char *items, int height) {
        const char *names[16]; int count = 0; size_t used = 0;
        while (items && *items && count < 16 && used < 2064) {
            size_t n = strnlen(items, 129); if (n > 128) return false;
            names[count++] = items; items += n + 1; used += n + 1;
        }
        if (!items || *items) return false;
        return combo(label, v, names, count, height);
    }
    static void begin_disabled(bool v) {
        current->disabled_stack.push_back(v); if (v) ++current->disabled;
        current->original->BeginDisabled(v);
    }
    static void end_disabled() {
        if (!current->disabled_stack.empty()) { if (current->disabled_stack.back()) --current->disabled; current->disabled_stack.pop_back(); }
        current->original->EndDisabled();
    }
    void tick(reshade::api::effect_runtime *runtime) {
        if (!enabled) { clear(); reason = "Bridge is off"; return; }
        HMODULE module = GetModuleHandleW(L"renodx-dlss5.addon64");
        if (!module) { clear(); reason = "RenoDX is not loaded"; return; }
        if (module != checked) { checked = module; valid = dlss5_binary::backend_matches(module); }
        if (!valid) { clear(); reason = "Unsupported RenoDX binary; requires the supplied 8.5.0-rc10"; return; }
        auto base = reinterpret_cast<unsigned char *>(module);
        auto slot = reinterpret_cast<const imgui_function_table **>(base + 0x2e8fa0);
        original = imgui_function_table_instance();
        if (*slot != original) { clear(); reason = "Unexpected ImGui interface; bridge refused"; return; }
        // Validate the in-memory initialization and registration sites as well
        // as the on-disk hash. Never guess offsets for another build.
        // Pin the registration, ImGui ABI initialization, and panel-body prologue.
        // 8.5's outer callback clips offscreen child windows; call its panel body,
        // whose sole argument is the same effect_runtime*, after all three checks.
        const unsigned char init[] = {0xb9,0x32,0x4b,0,0,0xff,0xd0,0x48,0x89,0x05,0xd9,0xe0,0x1c,0};
        const unsigned char callback[] = {0x48,0x8d,0x15,0x37,0xbd,0xfa,0xff,0x48,0x8d,0x0d,0x88,0x87,0x05,0,0xff,0xd0};
        const unsigned char body[] = {0x48,0x8b,0xc4,0x48,0x89,0x58,0x08,0x48,0x89,0x78,0x18,0x55};
        if (memcmp(base + 0x11aeb9, init, sizeof(init)) ||
            memcmp(base + 0x1072c2, callback, sizeof(callback)) ||
            memcmp(base + 0x75a70, body, sizeof(body))) {
            clear(); reason = "RenoDX code fingerprint mismatch"; return;
        }
        std::unique_lock<std::mutex> lock(invocation, std::try_to_lock);
        if (!lock.owns_lock() || current) return;
        imgui_function_table table = *original;
        // Layout is irrelevant to offscreen evaluation. Tree pushes stay balanced;
        // no buttons, reports, captures, links or window commands are activated.
        table.CollapsingHeader = +[](const char *, ImGuiTreeNodeFlags) { return true; };
        table.TreeNodeExV = +[](const char *id, ImGuiTreeNodeFlags flags, const char *, va_list) {
            if (!(flags & ImGuiTreeNodeFlags_NoTreePushOnOpen)) current->original->TreePush(id);
            return true;
        };
        table.TreeNodeExV2 = +[](const void *id, ImGuiTreeNodeFlags flags, const char *, va_list) {
            if (!(flags & ImGuiTreeNodeFlags_NoTreePushOnOpen)) current->original->TreePush2(id);
            return true;
        };
        table.SliderFloat = slider; table.Checkbox = checkbox;
        table.Button = button; table.SmallButton = small_button; table.InvisibleButton = invisible;
        table.Combo = combo; table.Combo2 = combo2;
        table.BeginDisabled = begin_disabled; table.EndDisabled = end_disabled;
        table.PushID = +[](const char *id) {
            current->id_stack.emplace_back(id); current->original->PushID(id);
        };
        table.PushID2 = +[](const char *begin, const char *end) {
            current->id_stack.emplace_back(begin, end); current->original->PushID2(begin, end);
        };
        table.PushID3 = +[](const void *id) {
            current->id_stack.emplace_back(); current->original->PushID3(id);
        };
        table.PushID4 = +[](int id) {
            current->id_stack.emplace_back(); current->original->PushID4(id);
        };
        table.PopID = +[]() {
            if (!current->id_stack.empty()) current->id_stack.pop_back();
            current->original->PopID();
        };
        id_stack.clear();
        disabled = 0; disabled_stack.clear();
        for (auto &f : fields) f.seen = f.writable = false;
        ImGui::SetNextWindowPos(ImVec2(-30000, -30000)); ImGui::SetNextWindowSize(ImVec2(600, 1000));
        // This helper disappears between the 10 Hz reads. NoInputs alone does
        // not stop ImGui focusing a newly appearing window, which steals menu
        // focus and dismisses dropdowns repeatedly while Image quality is open.
        ImGui::Begin("##PhotoStudioNRAdapter", nullptr, ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);
        auto atomic_slot = reinterpret_cast<void *volatile *>(base + 0x2e8fa0);
        if (InterlockedCompareExchangePointer(atomic_slot, &table, const_cast<imgui_function_table *>(original)) != original) {
            ImGui::End(); clear(); reason = "UI dispatch changed; bridge refused"; return;
        }
        {
            struct guard {
                void *volatile *slot; const imgui_function_table *old; imgui_function_table *temporary;
                ~guard() { InterlockedCompareExchangePointer(slot, const_cast<imgui_function_table *>(old), temporary); current = nullptr; }
            } restore {atomic_slot, original, &table};
            current = this;
            reinterpret_cast<void (*)(reshade::api::effect_runtime *)>(base + 0x75a70)(runtime);
        }
        ImGui::End();
        // Commands for a hidden/disabled control expire, never apply later.
        for (auto &f : fields) if (!f.seen || !f.writable) f.pending = f.confirming = false;
        active = fields[0].seen && fields[1].seen && fields[2].seen && fields[15].seen && fields[26].seen;
        reason = active ? "" : "RenoDX controls unavailable";
    }
};
}
