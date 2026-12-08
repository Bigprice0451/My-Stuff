#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <limits>
#include <mutex>

#define ImTextureID ImU64
#include "../third_party/imgui/imgui.h"
#include <reshade.hpp>

#include "free_camera_math.hpp"
#include "performance_capture.hpp"
#include "shader_capture.hpp"
#include "shadow_telemetry.hpp"
#include "raw_mouse_input.hpp"
#include "camera_switch_controls.hpp"
#include "camera_switch_telemetry.hpp"
#include "photo_playback_runtime.hpp"
#include "native_photo_callback.hpp"
#include "native_focus_pause_patch.hpp"
#include "photo_exit_guard.hpp"
#include "native_taa_runtime.hpp"
#include "native_lockpick_camera.hpp"
#include "chloe_model_detail.hpp"
#include "native_aiming_hud.hpp"
#include "supported_game.hpp"
#include "dlaa_host.hpp"
#include "photo_folder_dialog.hpp"
#include "body_pose_runtime.hpp"
#include "body_pose_library.generated.hpp"
#include "expression_pose_library.generated.hpp"
#include "camera_bookmark_session.hpp"
#include "native_photo_camera.hpp"
#include "native_sun_runtime.hpp"
#include "photo_options_ui.hpp"
#include "native_photo_dof.hpp"
#include "native_camera_recenter.hpp"
#include "native_ultrawide.hpp"
#include "native_shadow_resolution.hpp"
#include "native_shadow_range.hpp"
#include "shadow_cascade_blend.hpp"
#include "upscaler_configuration.hpp"
#include "render_scale_settings.hpp"
#include "dlss5_controls.hpp"
#include "native_cutscene_photo_key.hpp"
#include "native_expression_selector.hpp"
#include "pose_editor_ui.hpp"
#include "hand_pose_ui.hpp"
#include "photo_studio_navigation_ui.hpp"
#include "pose_preview_ui.hpp"
#include "native_face_diagnostics.hpp"
#include "native_face_ui.hpp"
#include "tongue_ui.hpp"
#include "accessory_ui.hpp"
#include "pose_library_bridge.hpp"
#include "native_player_placement.hpp"
#include "cinematic_rewind_coordinator.hpp"
#include "cinematic_rewind_attachments.hpp"
#include "cinematic_rewind_ui.hpp"

namespace
{
using free_camera::Quaternion;
using free_camera::Vec3;

constexpr std::uintptr_t photo_mode_active_rva = 0x3EC258C;
constexpr std::uintptr_t photo_mode_ui_visible_rva = 0x3EC258D;
constexpr std::uintptr_t photo_mode_update_rva = 0x0C149A0;
constexpr std::uintptr_t camera_manager_getter_rva = 0x1C06420;
constexpr std::uintptr_t enable_manual_camera_rva = 0x1C074E0;
constexpr std::uintptr_t disable_manual_camera_rva = 0x1C07640;
constexpr std::uintptr_t manual_camera_vtable_slot_rva = 0x2BB7D50 + 64 * sizeof(void *);
constexpr std::uintptr_t manual_camera_update_rva = 0x1F78290;
constexpr std::size_t manual_position_offset = 0x3C0;
constexpr std::size_t manual_rotation_offset = 0x3D0;

constexpr std::array<std::uint8_t, 19> expected_photo_update_prologue = {
    0x48, 0x8B, 0xC4,
    0x55,
    0x41, 0x54,
    0x41, 0x55,
    0x41, 0x56,
    0x41, 0x57,
    0x48, 0x8D, 0xA8, 0xD8, 0xFB, 0xFF, 0xFF
};

struct SectionView
{
    std::uint8_t *begin = nullptr;
    std::size_t size = 0;
    bool executable = false;
    bool writable = false;
};

struct ImageView
{
    std::uint8_t *base = nullptr;
    std::size_t size = 0;
    SectionView sections[IMAGE_NUMBEROF_DIRECTORY_ENTRIES] = {};
    std::size_t section_count = 0;
};

struct Configuration
{
    bool enable_photo_mode_in_cutscenes = true;
    bool remove_cutscene_fov_limit = true;
    bool disable_fixed_visibility_position = true;
    bool disable_ceiling_clip = true;
    bool reapply_every_frame = true;
    bool enable_free_camera = true;
    bool require_right_mouse_button = true;
    bool invert_vertical_keys = true;
    bool dlaa = true;
    int render_scale_preset=0,custom_render_percent=100;
    bool lockpick_rear_camera = true;
    bool disable_camera_recenter = false;
    bool original_camera_other_outfits = true;
    bool lockpick_opposite_side = false;
    bool ledge_rear_camera = true;
    bool ledge_opposite_side = false;
    int ledge_vertical_percent = action_camera::default_ledge_vertical_percent;
    bool aiming_reference_camera = true;
    bool reduce_aiming_bob = true;
    bool lever_rear_camera = false;
    bool map_rear_camera = false;
    bool phone_rear_camera = false;
    int lever_camera_side = 0;
    float movement_speed = 3.0f;
    float vertical_speed_multiplier = 2.0f / 3.0f;
    float boost_multiplier = 4.0f;
    float mouse_sensitivity = 0.000375f;
};

struct PatchTargets
{
    volatile char *always_enable_photo_mode = nullptr;
    volatile char *no_fov_limit_in_igcs = nullptr;
    volatile LONG *use_fixed_visibility_position = nullptr;
    volatile LONG *clip_to_ceiling = nullptr;
};

struct CameraState
{
    bool initialized = false;
    Vec3 position = {};
    float position_w = 1.0f;
    Quaternion rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    LARGE_INTEGER previous_time = {};
};

using PhotoModeUpdate = void (*)();
using ManualCameraUpdate = void *(*)(void *camera_control, void *output, const void *instance_info);
using GetCameraManager = void *(*)(int screen_index);
using SetManualCamera = void (*)(void *camera_manager);

HMODULE g_addon_module = nullptr;
std::uintptr_t g_game_base = 0;
Configuration g_configuration;
PatchTargets g_targets;
CameraState g_camera_state;
// Store is used only by the ReShade/UI thread; Session carries copied commands
// to camera updates, so filesystem work never holds the camera/animation gates.
camera_bookmarks::Store g_camera_bookmarks;
std::filesystem::path g_camera_bookmark_path; // Configured destination survives an initial corrupt store.
camera_bookmarks::Session g_camera_bookmark_session;
thumbnail_camera::Session g_thumbnail_camera;
native_photo_camera::Runtime g_native_photo_camera;
native_photo_projection::Runtime g_native_photo_projection;
native_sun::Runtime g_native_sun;
native_photo_options::Runtime g_native_photo_options;
native_photo_dof::Runtime g_native_photo_dof;
native_photo_frames::Runtime g_native_photo_frames;
native_ultrawide::Runtime g_native_ultrawide;
native_shadow_resolution::Runtime g_shadow_resolution;
native_cutscene_photo_key::Runtime g_cutscene_photo_key;
native_camera_recenter::Runtime g_camera_recenter;
native_expression::Runtime g_native_expressions;
std::atomic<bool> g_native_expressions_ready=false;
pose_editor::Panel g_pose_editor_panel;
hand_poses::Panel g_hand_pose_panel;
pose_preview::Panel g_pose_previews;
native_face::Panel g_native_face_panel;
tongue::Panel g_tongue_panel;
accessory::Panel g_accessory_panel;
std::atomic<void *> g_thumbnail_window=nullptr;
std::atomic<reshade::api::color_space> g_thumbnail_color=reshade::api::color_space::unknown;
std::string g_camera_bookmark_status;
bool g_face_diagnostic_pending=false;
std::string g_face_diagnostic_status;
photo_playback::Runtime g_photo_playback;
photo_exit_guard::Runtime g_photo_exit_guard;
photo_playback::FreshKeyPress g_native_taa_key;
native_taa::Runtime g_native_taa;
action_camera::Runtime g_action_camera;
camera_switch::Controls g_camera_switch;
chloe_model_detail::Runtime g_chloe_model_detail;
aiming_hud::Runtime g_aiming_hud;
dlaa_host::Runtime g_dlaa;
upscaler_configuration::Runtime g_upscaler;
dlss5_controls::Panel g_dlss5;
std::atomic<supported_game::Target> g_game_target=supported_game::Target::unsupported;
std::once_flag g_upscaler_configured;
photo_folder_dialog::Runtime g_photo_folder;
eye_gaze::Runtime g_eye_gaze;
expression_pose::Runtime g_expressions;
cloth_pose::Runtime g_cloth_pose;
body_pose::Runtime g_body_pose;
void observe_body_motion(void *, void *processing)
{
    g_body_pose.apply_motion_after_solve(processing);
}
void observe_character_hierarchy(void *result, void *processing)
{
    observe_body_motion(result,processing);
    cloth_pose::Runtime::observe_hierarchy(result,processing);
}
pose_library_bridge::Server<pose_library_bridge::Backend> g_pose_library_bridge{{g_body_pose}};
native_player_placement::Runtime g_player_placement;
native_cinematic_rewind::Runtime g_cinematic_rewind;
cinematic_rewind::Coordinator g_rewind_coordinator;
std::atomic<bool> g_rewind_ready=false;
SRWLOCK g_camera_state_lock = SRWLOCK_INIT;
PhotoModeUpdate g_original_photo_mode_update = nullptr;
ManualCameraUpdate g_original_manual_camera_update = nullptr;
std::atomic<bool> g_manual_camera_ready{false};
GetCameraManager g_get_camera_manager = nullptr;
SetManualCamera g_enable_manual_camera = nullptr;
SetManualCamera g_disable_manual_camera = nullptr;
void *g_photo_update_trampoline = nullptr;
std::atomic<bool> g_manual_camera_owned = false;
std::atomic<bool> g_reshade_overlay_open = false;
std::atomic<bool> g_camera_with_overlay = false;
// Owned only by the ReShade render callbacks, never the native update thread.
photo_studio_sections::Navigation g_sections;
photo_studio_sections::Menu g_sections_menu;
bool g_section_order_save_failed=false;
pose_editor_camera::Channel g_overlay_camera_input;
std::atomic<bool> g_camera_baseline_observed = false;
std::atomic<bool> g_movement_input_observed = false;
std::atomic<bool> g_mouse_input_observed = false;
constexpr LONG executable_check_failed = -2;
volatile LONG g_initialization_state = 0;

bool is_within_image(const ImageView &image, const std::uint8_t *address, std::size_t length)
{
    if (address < image.base || length > image.size)
        return false;
    const std::size_t offset = static_cast<std::size_t>(address - image.base);
    return offset <= image.size - length;
}

bool is_in_writable_section(const ImageView &image, const std::uint8_t *address, std::size_t length)
{
    for (std::size_t index = 0; index < image.section_count; ++index)
    {
        const SectionView &section = image.sections[index];
        if (!section.writable || address < section.begin)
            continue;
        const std::size_t offset = static_cast<std::size_t>(address - section.begin);
        if (offset <= section.size && length <= section.size - offset)
            return true;
    }
    return false;
}

bool create_image_view(HMODULE module, ImageView &image)
{
    auto *base = reinterpret_cast<std::uint8_t *>(module);
    if (base == nullptr)
        return false;
    const auto *dos_header = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    if (dos_header->e_magic != IMAGE_DOS_SIGNATURE || dos_header->e_lfanew <= 0)
        return false;
    const auto *nt_headers = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + dos_header->e_lfanew);
    if (nt_headers->Signature != IMAGE_NT_SIGNATURE ||
        nt_headers->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt_headers->OptionalHeader.SizeOfImage == 0)
    {
        return false;
    }
    image.base = base;
    image.size = nt_headers->OptionalHeader.SizeOfImage;
    image.section_count = nt_headers->FileHeader.NumberOfSections;
    if (image.section_count > _countof(image.sections))
        return false;
    const IMAGE_SECTION_HEADER *section_headers = IMAGE_FIRST_SECTION(nt_headers);
    for (std::size_t index = 0; index < image.section_count; ++index)
    {
        const IMAGE_SECTION_HEADER &header = section_headers[index];
        if (header.VirtualAddress >= image.size)
            return false;
        const std::size_t maximum_size = image.size - header.VirtualAddress;
        const std::size_t requested_size = header.Misc.VirtualSize != 0
            ? header.Misc.VirtualSize
            : header.SizeOfRawData;
        SectionView &section = image.sections[index];
        section.begin = base + header.VirtualAddress;
        section.size = std::min(requested_size, maximum_size);
        section.executable = (header.Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
        section.writable = (header.Characteristics & IMAGE_SCN_MEM_WRITE) != 0;
    }
    return true;
}

std::uint8_t *find_ascii_string(const ImageView &image, const char *value)
{
    const std::size_t value_size = std::strlen(value) + 1;
    for (std::size_t section_index = 0; section_index < image.section_count; ++section_index)
    {
        const SectionView &section = image.sections[section_index];
        if (section.size < value_size)
            continue;
        for (std::size_t offset = 0; offset <= section.size - value_size; ++offset)
        {
            if (std::memcmp(section.begin + offset, value, value_size) == 0)
                return section.begin + offset;
        }
    }
    return nullptr;
}

std::uint8_t *resolve_rip_relative(std::uint8_t *instruction, std::size_t instruction_size)
{
    std::int32_t displacement = 0;
    std::memcpy(&displacement, instruction + instruction_size - sizeof(displacement), sizeof(displacement));
    return instruction + instruction_size + displacement;
}

std::uint8_t *find_rip_reference(
    const ImageView &image,
    const std::uint8_t *target,
    const std::uint8_t *prefix,
    std::size_t prefix_size)
{
    const std::size_t instruction_size = prefix_size + sizeof(std::int32_t);
    for (std::size_t section_index = 0; section_index < image.section_count; ++section_index)
    {
        const SectionView &section = image.sections[section_index];
        if (!section.executable || section.size < instruction_size)
            continue;
        for (std::size_t offset = 0; offset <= section.size - instruction_size; ++offset)
        {
            std::uint8_t *instruction = section.begin + offset;
            if (std::memcmp(instruction, prefix, prefix_size) == 0 &&
                resolve_rip_relative(instruction, instruction_size) == target)
            {
                return instruction;
            }
        }
    }
    return nullptr;
}

volatile char *find_debug_boolean(const ImageView &image, const char *label)
{
    static constexpr std::uint8_t label_reference_prefix[] = {0x48, 0x8D, 0x15};
    static constexpr std::uint8_t value_load_prefix[] = {0x0F, 0xB6, 0x05};
    static constexpr std::uint8_t value_address_prefix[] = {0x48, 0x8D, 0x05};
    std::uint8_t *label_address = find_ascii_string(image, label);
    std::uint8_t *label_reference = label_address != nullptr
        ? find_rip_reference(image, label_address, label_reference_prefix, sizeof(label_reference_prefix))
        : nullptr;
    if (label_reference == nullptr)
        return nullptr;
    std::uint8_t *loaded_address = nullptr;
    std::uint8_t *addressed_address = nullptr;
    for (std::size_t offset = 7; offset + 7 <= 112; ++offset)
    {
        std::uint8_t *candidate = label_reference + offset;
        if (!is_within_image(image, candidate, 7))
            break;
        if (std::memcmp(candidate, value_load_prefix, sizeof(value_load_prefix)) == 0)
            loaded_address = resolve_rip_relative(candidate, 7);
        else if (std::memcmp(candidate, value_address_prefix, sizeof(value_address_prefix)) == 0)
            addressed_address = resolve_rip_relative(candidate, 7);
        if (loaded_address != nullptr && addressed_address == loaded_address)
        {
            return is_in_writable_section(image, loaded_address, sizeof(char))
                ? reinterpret_cast<volatile char *>(loaded_address)
                : nullptr;
        }
    }
    return nullptr;
}

volatile LONG *find_registered_integer(const ImageView &image, const char *name)
{
    static constexpr std::uint8_t name_reference_prefix[] = {0x4C, 0x8D, 0x05};
    static constexpr std::uint8_t value_store_prefix[] = {0x89, 0x05};
    std::uint8_t *name_address = find_ascii_string(image, name);
    std::uint8_t *name_reference = name_address != nullptr
        ? find_rip_reference(image, name_address, name_reference_prefix, sizeof(name_reference_prefix))
        : nullptr;
    if (name_reference == nullptr)
        return nullptr;
    for (std::size_t offset = 7; offset + 6 <= 96; ++offset)
    {
        std::uint8_t *candidate = name_reference + offset;
        if (!is_within_image(image, candidate, 6))
            break;
        if (std::memcmp(candidate, value_store_prefix, sizeof(value_store_prefix)) != 0)
            continue;
        std::uint8_t *address = resolve_rip_relative(candidate, 6);
        return is_in_writable_section(image, address, sizeof(LONG))
            ? reinterpret_cast<volatile LONG *>(address)
            : nullptr;
    }
    return nullptr;
}

const std::filesystem::path &addon_directory()
{
    static const std::filesystem::path directory = []() -> std::filesystem::path {
        std::wstring path(32768, L'\0');
        const DWORD size = GetModuleFileNameW(g_addon_module, path.data(), static_cast<DWORD>(path.size()));
        if (!size || size >= path.size()) return {};
        path.resize(size);
        return std::filesystem::path(supported_game::disk_path(path)).parent_path();
    }();
    return directory;
}

const wchar_t *configuration_path()
{
    const auto &dir = addon_directory();
    if (dir.empty()) return nullptr;
    static const auto file = dir / L"UnchartedPhotoModeFix.ini";
    return file.c_str();
}

float read_float_setting(const wchar_t *path, const wchar_t *key, float fallback, float minimum, float maximum)
{
    wchar_t text[64] = {};
    wchar_t fallback_text[64] = {};
    _snwprintf_s(fallback_text, _countof(fallback_text), _TRUNCATE, L"%.6g", fallback);
    GetPrivateProfileStringW(L"FreeCamera", key, fallback_text, text, static_cast<DWORD>(_countof(text)), path);
    wchar_t *end = nullptr;
    const float value = std::wcstof(text, &end);
    if (end == text || !std::isfinite(value))
        return fallback;
    return std::clamp(value, minimum, maximum);
}

void configure_upscaler_runtime()
{
    std::call_once(g_upscaler_configured, [] {
        const auto *settings = configuration_path();
        if (settings) g_upscaler.configure(addon_directory(), settings);
    });
}

void load_configuration()
{
    const auto *path = configuration_path();
    if (!path)
        return;
    configure_upscaler_runtime();
    g_camera_switch.load(path);
    wchar_t section_order[256]{};
    GetPrivateProfileStringW(L"PhotoStudio",L"SectionOrder",L"",section_order,_countof(section_order),path);
    g_sections.load(section_order);
    auto read_bool = [&path](const wchar_t *section, const wchar_t *key, bool fallback) {
        return GetPrivateProfileIntW(section, key, fallback ? 1 : 0, path) != 0;
    };
    g_configuration.enable_photo_mode_in_cutscenes = read_bool(L"PhotoMode", L"EnablePhotoModeInCutscenes", true);
    g_configuration.remove_cutscene_fov_limit = read_bool(L"PhotoMode", L"RemoveCutsceneFovLimit", true);
    g_configuration.disable_fixed_visibility_position = read_bool(L"PhotoMode", L"DisableFixedVisibilityPosition", true);
    g_configuration.disable_ceiling_clip = read_bool(L"PhotoMode", L"DisableCeilingClip", true);
    g_configuration.reapply_every_frame = read_bool(L"PhotoMode", L"ReapplyEveryFrame", true);
    g_native_ultrawide.request(read_bool(L"Ultrawide",L"Enabled",true));
    g_shadow_resolution.request(read_bool(L"ImageQuality",L"HighQualityEnvironmentalShadows",true));
    g_shadow_resolution.request_character(read_bool(L"ImageQuality",L"HighQualityCharacterShadows",true));
    const auto space_action=GetPrivateProfileIntW(L"PhotoMode",L"CutsceneSpaceAction",3,path);
    if(space_action<=2)g_cutscene_photo_key.select(static_cast<native_cutscene_photo_key::Runtime::Action>(space_action));
    else g_cutscene_photo_key.request(read_bool(L"PhotoMode",L"SpaceOpensPhotoModeInCutscenes",false));
    g_native_photo_frames.set(g_native_ultrawide.requested()||read_bool(L"PhotoMode",L"FitFramesToUltrawide",false));
    g_chloe_model_detail.set_shoes(read_bool(L"Character",L"KeepShoesOn",true));
    g_chloe_model_detail.select_alternate(read_bool(L"Character",L"Genesis9Appearance",false));
    g_body_pose.set_motion_enabled(read_bool(L"Character",L"UHSBodyPhysics",false));
    g_body_pose.set_motion_intensity(static_cast<int>(GetPrivateProfileIntW(L"Character",L"PhysicsIntensityPercent",100,path)));
    g_configuration.enable_free_camera = read_bool(L"FreeCamera", L"Enabled", true);
    g_camera_with_overlay.store(read_bool(L"FreeCamera",L"AllowControlsWithReShade",false));
    g_configuration.require_right_mouse_button = read_bool(L"FreeCamera", L"RequireRightMouseButton", true);
    g_configuration.invert_vertical_keys = read_bool(L"FreeCamera", L"InvertVerticalKeys", true);
    g_configuration.dlaa = read_bool(L"ImageQuality", L"DLAA", true);
    const auto scale=render_scale::load(path);
    g_configuration.render_scale_preset=scale.preset;g_configuration.custom_render_percent=scale.custom;
    g_dlaa.set_render_percent(render_scale::percent(g_configuration.render_scale_preset,g_configuration.custom_render_percent));
    g_chloe_model_detail.request(read_bool(L"ImageQuality", L"HighestQualityChloe", false));
    g_aiming_hud.request(read_bool(L"AimingCamera", L"FadeWeaponHud", false));
    g_aiming_hud.request_opacity(GetPrivateProfileIntW(L"AimingCamera", L"HudOpacityPercent",64,path));
    g_configuration.lockpick_rear_camera = read_bool(L"LockpickingCamera", L"RearThreeQuarter", true);
    g_configuration.disable_camera_recenter = read_bool(L"ActionCamera",L"DisableAutomaticRecentering",false);
    g_configuration.original_camera_other_outfits = read_bool(L"ActionCamera",L"OriginalCameraForOtherOutfits",true);
    g_configuration.lockpick_opposite_side = read_bool(L"LockpickingCamera", L"OppositeSide", false);
    g_configuration.ledge_rear_camera = read_bool(L"LedgeCamera", L"RearThreeQuarter", true);
    g_configuration.ledge_opposite_side = read_bool(L"LedgeCamera", L"OppositeSide", false);
    g_configuration.ledge_vertical_percent = std::clamp(static_cast<int>(GetPrivateProfileIntW(
        L"LedgeCamera", L"VerticalSensitivityPercent", action_camera::default_ledge_vertical_percent, path)), 10, 100);
    g_configuration.aiming_reference_camera = read_bool(L"AimingCamera", L"ReferenceView", true);
    g_configuration.reduce_aiming_bob = read_bool(L"AimingCamera", L"ReduceWalkingBob", true);
    g_configuration.lever_rear_camera = read_bool(L"InteractionCamera", L"LeverRearView", false);
    g_configuration.map_rear_camera = read_bool(L"InteractionCamera", L"MapRearView", false);
    g_configuration.phone_rear_camera = read_bool(L"InteractionCamera", L"PhoneRearView", false);
    g_configuration.lever_camera_side = std::clamp(static_cast<int>(GetPrivateProfileIntW(
        L"InteractionCamera",L"LeverSide",0,path)),0,2);
    const Configuration defaults;
    g_configuration.movement_speed = read_float_setting(path, L"MovementSpeed", defaults.movement_speed, 0.01f, 1000.0f);
    g_configuration.vertical_speed_multiplier = read_float_setting(path, L"VerticalSpeedMultiplier", defaults.vertical_speed_multiplier, 0.01f, 1.0f);
    g_configuration.boost_multiplier = read_float_setting(path, L"BoostMultiplier", defaults.boost_multiplier, 1.0f, 100.0f);
    g_configuration.mouse_sensitivity = read_float_setting(path, L"MouseSensitivity", defaults.mouse_sensitivity, 0.00001f, 0.1f);
}

bool resolve_patch_targets()
{
    ImageView image;
    if (!create_image_view(GetModuleHandleW(nullptr), image))
        return false;
    if (g_configuration.enable_photo_mode_in_cutscenes &&
        (g_targets.always_enable_photo_mode = find_debug_boolean(image, "Always Enable Photo Mode")) == nullptr)
        return false;
    if (g_configuration.remove_cutscene_fov_limit &&
        (g_targets.no_fov_limit_in_igcs = find_debug_boolean(image, "No FOV Limit in IGCs")) == nullptr)
        return false;
    if (g_configuration.disable_fixed_visibility_position &&
        (g_targets.use_fixed_visibility_position = find_registered_integer(image, "photo-mode-use-fixed-vis-pos")) == nullptr)
        return false;
    if (g_configuration.disable_ceiling_clip &&
        (g_targets.clip_to_ceiling = find_registered_integer(image, "photo-mode-clip-to-ceiling")) == nullptr)
        return false;
    return true;
}

void apply_patch_values()
{
    if (g_configuration.enable_photo_mode_in_cutscenes)
        *g_targets.always_enable_photo_mode = 1;
    if (g_configuration.remove_cutscene_fov_limit)
        *g_targets.no_fov_limit_in_igcs = 1;
    if (g_configuration.disable_fixed_visibility_position)
        InterlockedExchange(g_targets.use_fixed_visibility_position, 0);
    if (g_configuration.disable_ceiling_clip)
        InterlockedExchange(g_targets.clip_to_ceiling, 0);
}

bool game_is_foreground()
{
    const HWND foreground = GetForegroundWindow();
    DWORD process_id = 0;
    if (foreground == nullptr || GetWindowThreadProcessId(foreground, &process_id) == 0)
        return false;
    return process_id == GetCurrentProcessId();
}

bool key_down(int virtual_key)
{
    return (GetAsyncKeyState(virtual_key) & 0x8000) != 0;
}

double camera_delta_seconds(CameraState &state)
{
    static LARGE_INTEGER frequency = [] {
        LARGE_INTEGER value = {};
        QueryPerformanceFrequency(&value);
        return value;
    }();
    LARGE_INTEGER now = {};
    QueryPerformanceCounter(&now);
    if (state.previous_time.QuadPart == 0 || frequency.QuadPart == 0)
    {
        state.previous_time = now;
        return 0.0;
    }
    const double elapsed = static_cast<double>(now.QuadPart - state.previous_time.QuadPart) /
                           static_cast<double>(frequency.QuadPart);
    state.previous_time = now;
    return std::clamp(elapsed, 0.0, 0.05);
}

bool update_mouse_rotation(CameraState &state)
{
    const raw_mouse::Delta delta = raw_mouse::consume(true,
        g_configuration.require_right_mouse_button || g_pose_editor_panel.cursor_mode() || g_tongue_panel.cursor_mode());
    if (delta.x == 0 && delta.y == 0)
        return false;
    // Cursor polling races the game's own recentering. Consume each raw motion
    // packet once, independent of screen edges, scaling and cursor warps.
    const float yaw = static_cast<float>(delta.x) * g_configuration.mouse_sensitivity;
    const float pitch = static_cast<float>(delta.y) * g_configuration.mouse_sensitivity;
    state.rotation = free_camera::mouse_look(state.rotation, yaw, pitch);
    return true;
}

camera_bookmarks::Session::Context bookmark_context(const native_photo_camera::Snapshot &native)
{
    return {std::string("tll:level-set:") + native.level.name.data(), native.level.manager,
            native.level.set, native.level.name_pointer, native.level.name_id, native.level.stage};
}

void update_camera_state(void *camera_control, void *output)
{
    if (camera_control == nullptr || output == nullptr)
        return;
    auto *values = static_cast<float *>(output);
    native_photo_camera::Snapshot native_camera;
    const bool bookmarks_available = g_native_photo_camera.read(native_camera);
    const auto context = bookmarks_available ? bookmark_context(native_camera) : camera_bookmarks::Session::Context{};
    const bool thumbnail_active=g_thumbnail_camera.active();
    std::uint32_t thumbnail_body_epoch=0;bool thumbnail_frozen=false;
    if(thumbnail_active)
    {const auto body=g_body_pose.snapshot();thumbnail_body_epoch=body.epoch;thumbnail_frozen=body.frozen;}
    AcquireSRWLockExclusive(&g_camera_state_lock);
    CameraState &state = g_camera_state;
    if (!state.initialized)
    {
        state.position = {values[0], values[1], values[2]};
        state.position_w = values[3];
        state.rotation = free_camera::normalized({values[4], values[5], values[6], values[7]});
        QueryPerformanceCounter(&state.previous_time);
        state.initialized = true;
        if (!g_camera_baseline_observed.exchange(true, std::memory_order_relaxed))
            reshade::log::message(reshade::log::level::info,
                "Uncharted Free Camera: acquired the current camera transform.");
    }
    const bool restored = !thumbnail_active&&g_camera_bookmark_session.apply_pending(bookmarks_available, context,
        [&](const camera_bookmarks::Transform &view)
        {
            // Native lens validation and all six lens writes precede the local
            // pos/quat commit. Rejection leaves the entire camera unchanged.
            if (!g_native_photo_camera.restore_lens(native_camera, view.fov_degrees, view.roll_degrees))
                return false;
            state.position = {view.position[0], view.position[1], view.position[2]};
            state.rotation = {view.quaternion[0], view.quaternion[1], view.quaternion[2], view.quaternion[3]};
            native_camera.fov.current = view.fov_degrees;
            native_camera.fov.target = view.fov_degrees;
            native_camera.fov.velocity = 0;
            native_camera.roll.current = native_photo_camera::wrap_roll(view.roll_degrees);
            native_camera.roll.target = native_camera.roll.current;
            native_camera.roll.velocity = 0;
            QueryPerformanceCounter(&state.previous_time);
            raw_mouse::consume(false);
            return true;
        });
    const double delta_seconds = camera_delta_seconds(state);
    // WASD also navigates native Photo Mode settings. H gives that menu sole
    // input ownership while visible; hiding it resumes free-camera controls.
    const bool native_menu_visible =
        *reinterpret_cast<volatile std::uint8_t *>(g_game_base + photo_mode_ui_visible_rva) != 0;
    const auto now=GetTickCount64(),focus=raw_mouse::focus_generation();
    const auto epoch=g_body_pose.snapshot().epoch;
    auto editor_input=g_pose_editor_panel.camera_input(now,focus,epoch);
    if(!editor_input.owned&&g_camera_with_overlay.load(std::memory_order_relaxed)&&
        g_reshade_overlay_open.load(std::memory_order_relaxed))
        editor_input=g_overlay_camera_input.consume(now,focus,epoch);
    const bool input_allowed=editor_input.owned ? editor_input.allowed :
        (!g_reshade_overlay_open.load(std::memory_order_relaxed)&&!g_pose_editor_panel.pointer_owned()&&!g_tongue_panel.pointer_owned());
    if (!thumbnail_active && !restored && game_is_foreground() && !native_menu_visible &&
        input_allowed)
    {
        bool rotated=false;
        if(!editor_input.owned||editor_input.motion==pose_editor_camera::Motion::raw_look)
            rotated=update_mouse_rotation(state);
        else
        {
            raw_mouse::consume(false);
            if(editor_input.motion==pose_editor_camera::Motion::look)
            {
                state.rotation=free_camera::mouse_look(state.rotation,editor_input.x*g_configuration.mouse_sensitivity,
                    editor_input.y*g_configuration.mouse_sensitivity);
                rotated=editor_input.x!=0||editor_input.y!=0;
            }
            else if(editor_input.motion==pose_editor_camera::Motion::pan)
            {
                const auto right=free_camera::camera_right(state.rotation);
                const auto up=free_camera::rotate(state.rotation,{0,1,0});
                state.position=state.position+(right*(-editor_input.x)+up*editor_input.y)*editor_input.pan_metres_per_pixel;
            }
        }
        if (rotated &&
            !g_mouse_input_observed.exchange(true, std::memory_order_relaxed))
        {
            reshade::log::message(reshade::log::level::info,
                "Uncharted Free Camera: mouse-look input accepted.");
        }
        const float forward_input = editor_input.owned?editor_input.forward:static_cast<float>(key_down('W')) - static_cast<float>(key_down('S'));
        const float strafe_input = editor_input.owned?editor_input.strafe:static_cast<float>(key_down('D')) - static_cast<float>(key_down('A'));
        const float vertical_input = (editor_input.owned?editor_input.vertical:static_cast<float>(key_down('E')) - static_cast<float>(key_down('Q'))) *
                                     (g_configuration.invert_vertical_keys ? -1.0f : 1.0f);
        const bool movement_key_down = forward_input != 0.0f || strafe_input != 0.0f || vertical_input != 0.0f;
        const Vec3 movement = free_camera::movement_direction(state.rotation, forward_input,
            strafe_input, vertical_input, g_configuration.vertical_speed_multiplier);
        const float boost = (editor_input.owned?editor_input.boost:key_down(VK_SHIFT)) ? g_configuration.boost_multiplier : 1.0f;
        state.position = state.position + movement *
            (g_configuration.movement_speed * boost * static_cast<float>(delta_seconds));
        if (movement_key_down &&
            !g_movement_input_observed.exchange(true, std::memory_order_relaxed))
        {
            reshade::log::message(reshade::log::level::info,
                "Uncharted Free Camera: movement input accepted.");
        }
    }
    else
    {
        raw_mouse::consume(false);
    }
    values[0] = state.position.x;
    values[1] = state.position.y;
    values[2] = state.position.z;
    values[3] = state.position_w;
    values[4] = state.rotation.x;
    values[5] = state.rotation.y;
    values[6] = state.rotation.z;
    values[7] = state.rotation.w;
    camera_bookmarks::Transform thumbnail_view;
    if(thumbnail_active&&g_thumbnail_camera.override_view(g_camera_bookmark_session.snapshot().epoch,thumbnail_body_epoch,
        thumbnail_frozen,GetTickCount64(),thumbnail_view))
    {
        std::copy(thumbnail_view.position.begin(),thumbnail_view.position.end(),values);
        std::copy(thumbnail_view.quaternion.begin(),thumbnail_view.quaternion.end(),values+4);
    }
    std::memcpy(static_cast<std::uint8_t *>(camera_control) + manual_position_offset, values, sizeof(float) * 4);
    std::memcpy(static_cast<std::uint8_t *>(camera_control) + manual_rotation_offset, values + 4, sizeof(float) * 4);
    const camera_bookmarks::Transform view{{state.position.x, state.position.y, state.position.z},
        {state.rotation.x, state.rotation.y, state.rotation.z, state.rotation.w},
        native_camera.fov.current, native_photo_camera::wrap_roll(native_camera.roll.current)};
    ReleaseSRWLockExclusive(&g_camera_state_lock);
    if (bookmarks_available)
    {
        // Roll's final native smoothing stage runs just after this callback.
        // Wait for both lens channels to settle before offering an exact save;
        // camera restores remain usable during movement/smoothing.
        const auto settled = [](const native_photo_camera::SmoothValue &value) {
            return std::abs(value.current-value.target) <= 0.001f && std::abs(value.velocity) <= 0.001f;
        };
        g_camera_bookmark_session.publish(context, view, settled(native_camera.fov) && settled(native_camera.roll));
    }
    const auto targets = g_camera_bookmark_session.gaze_positions(view.position);
    // Publishing the target must not nest the camera and animation gates.
    g_eye_gaze.publish_targets({{targets[0][0],targets[0][1],targets[0][2]},
                               {targets[1][0],targets[1][1],targets[1][2]}});
}

void reset_camera_state()
{
    g_thumbnail_camera.cancel();
    raw_mouse::consume(false);
    AcquireSRWLockExclusive(&g_camera_state_lock);
    g_camera_state = {};
    ReleaseSRWLockExclusive(&g_camera_state_lock);
    g_camera_bookmark_session.observe(false, {});
}

void *manual_camera_update_hook(void *camera_control, void *output, const void *instance_info)
{
    void *result = g_original_manual_camera_update(camera_control, output, instance_info);
    if (g_manual_camera_owned.load(std::memory_order_acquire) &&
        *reinterpret_cast<volatile std::uint8_t *>(g_game_base + photo_mode_active_rva) != 0)
    {
        update_camera_state(camera_control, output);
    }
    return result;
}

void update_manual_camera_ownership()
{
    if (!g_manual_camera_ready.load(std::memory_order_acquire))
        return;
    const bool photo_mode_active =
        *reinterpret_cast<volatile std::uint8_t *>(g_game_base + photo_mode_active_rva) != 0;
    void *manager = g_get_camera_manager(0);
    if (manager == nullptr)
        return;
    auto *manual_enabled = reinterpret_cast<volatile LONG *>(
        static_cast<std::uint8_t *>(manager) + 0x128);
    if (photo_mode_active && !g_manual_camera_owned.load(std::memory_order_relaxed))
    {
        if (*manual_enabled == 0)
        {
            reset_camera_state();
            g_enable_manual_camera(manager);
            if (*manual_enabled != 0)
            {
                g_manual_camera_owned.store(true, std::memory_order_release);
                reshade::log::message(reshade::log::level::info,
                    "Uncharted Free Camera: active (WASD, Q/E, right-mouse look, Shift boost).");
            }
        }
    }
    else if (!photo_mode_active && g_manual_camera_owned.load(std::memory_order_relaxed))
    {
        if (*manual_enabled != 0)
            g_disable_manual_camera(manager);
        g_manual_camera_owned.store(false, std::memory_order_release);
        reset_camera_state();
        reshade::log::message(reshade::log::level::info, "Uncharted Free Camera: inactive.");
    }
}

void release_character_pose_overrides()
{
    // Match gaze -> expression -> body -> attachments without nesting gates.
    // Every complete-consumer barrier finishes before any scene clock advances.
    g_eye_gaze.release();
    g_expressions.release();
    g_body_pose.release();
    g_cloth_pose.release();
}

void release_photo_overrides()
{
    // A native relocation phase may enter facial/body consumers. Wait for it
    // before acquiring their gates, and before any Photo clock is released.
    g_player_placement.release();
    release_character_pose_overrides();
    if(g_native_expressions_ready.load(std::memory_order_acquire))g_native_expressions.release();
}

void release_custom_expression_before_native_choice()
{
    // Native Photo owns its full facial animation. Complete the custom-face
    // consumer barrier first; body editing and camera gaze have their own owners.
    g_expressions.release();
}

void cancel_pending_native_expression()
{
    g_native_expressions.cancel();
}

bool arm_rewind_attachments(void *,const cinematic_rewind::SeekRequest &request)
{
    return cinematic_rewind_attachments::arm(g_body_pose.owner_snapshot(),g_cloth_pose,
        &g_cinematic_rewind,request,&release_photo_overrides,&native_photo_callback::authorized);
}

cinematic_rewind::AttachmentState poll_rewind_attachments(void *,const cinematic_rewind::SeekRequest &request)
{
    return cinematic_rewind_attachments::poll(g_cloth_pose,request);
}

void cancel_rewind_attachments(void *,std::uint64_t epoch,std::uint64_t serial)
{
    cinematic_rewind_attachments::cancel(g_cloth_pose,epoch,serial);
}

void release_before_photo_exit()
{
    native_photo_callback::Scope scope(native_photo_callback::Kind::exit);
    release_photo_overrides();
    // Sun is a Photo property, so Space playback keeps it; only Photo exit
    // restores the entry controls before the native property owner is removed.
    g_native_sun.release_before_photo_exit();
    g_native_photo_options.invalidate();
}

bool prepare_photo_resume()
{
    native_photo_callback::Scope scope(native_photo_callback::Kind::update);
    if(!scope)return false;
    // The native selector owns a real animation layer, unlike the private
    // custom-face scratch. Finish None and drain rewind work before releasing
    // body consumers; audio stays paused until the final clock commit.
    if(g_native_expressions_ready.load(std::memory_order_acquire)&&!g_native_expressions.release())return false;
    const bool ready=!g_rewind_ready.load(std::memory_order_acquire)||g_rewind_coordinator.before_resume();
    return ready&&static_cast<bool>(scope);
}
bool commit_photo_resume()
{
    // Called under the playback adapter's final Action, after all barriers.
    return !g_rewind_ready.load(std::memory_order_acquire)||g_rewind_coordinator.commit_resume();
}
bool prepare_photo_exit(bool normal)
{
    native_photo_callback::Scope scope(native_photo_callback::Kind::exit);
    if(normal&&!scope)return false;
    if(normal&&g_native_expressions_ready.load(std::memory_order_acquire)&&!g_native_expressions.release())return false;
    return !g_rewind_ready.load(std::memory_order_acquire)||g_rewind_coordinator.prepare_exit(normal);
}
bool commit_photo_exit(bool normal)
{
    return !g_rewind_ready.load(std::memory_order_acquire)||g_rewind_coordinator.commit_exit(normal);
}
void after_photo_exit(bool normal)
{
    native_photo_callback::Scope scope(native_photo_callback::Kind::exit);
    if(g_rewind_ready.load(std::memory_order_acquire))g_rewind_coordinator.after_exit(normal);
}

void photo_mode_update_hook()
{
    g_cutscene_photo_key.finish_update();
    {
        performance_capture::Scope timing(performance_capture::Site::photo_before);
        native_photo_callback::Scope scope(native_photo_callback::Kind::update);
        if(scope)
        {
            const bool controls=game_is_foreground()&&!g_reshade_overlay_open.load(std::memory_order_relaxed);
            const bool shortcut_enabled=g_cutscene_photo_key.ready()&&
                (g_cutscene_photo_key.action()!=native_cutscene_photo_key::Runtime::Action::disabled||g_cutscene_photo_key.owns_hidden_session());
            g_cutscene_photo_key.prepare_update(shortcut_enabled&&controls,
                shortcut_enabled&&key_down(VK_SPACE),raw_mouse::focus_generation(),
                static_cast<native_cutscene_photo_key::Runtime::ReadCinematic>(&cinematic_state::read_active),
                &GetTickCount64,game_is_foreground());
            if(g_native_expressions_ready.load(std::memory_order_acquire))
                g_native_expressions.synchronize_before_original();
            g_native_sun.synchronize_before_original();
            g_native_photo_options.synchronize_before_original();
        }
    }
    // Original PhotoUpdate is a scheduled native job and may wait for other
    // native work. Never keep the adapter authorization across that boundary.
    const auto before = g_photo_playback.before_update(g_game_base);
    performance_capture::measure(performance_capture::Site::photo_native,[]{g_original_photo_mode_update();});
    g_cutscene_photo_key.after_update();
    performance_capture::Scope timing(performance_capture::Site::photo_after);
    native_photo_callback::Scope scope(native_photo_callback::Kind::update);
    if(!scope)
    {
        // Keep native entry/exit observation even when another callback owns
        // the adapters. Missing the first paused snapshot would leave Space
        // unavailable for the entire Photo session. No input or thaw is allowed.
        g_photo_playback.after_update(g_game_base,before,false,false,nullptr,false,false);
        return;
    }
    if(g_native_expressions_ready.load(std::memory_order_acquire))g_native_expressions.after_original();
    g_native_sun.synchronize_after_original();
    g_native_photo_options.synchronize_after_original();
    update_manual_camera_ownership();
    static std::uint64_t observed_focus_generation = 0;
    const auto focus_generation = raw_mouse::focus_generation();
    const bool focus_changed=focus_generation!=observed_focus_generation;
    if (focus_changed)
    {
        observed_focus_generation = focus_generation;
        g_photo_playback.invalidate_input();
        g_native_taa_key.update(false, false, false);
    }
    const bool controls_allowed = game_is_foreground() &&
        !g_reshade_overlay_open.load(std::memory_order_relaxed) &&
        *reinterpret_cast<volatile std::uint8_t *>(g_game_base + 0x3EC29E1) == 0;
    if (!game_is_foreground())
        g_body_pose.cancel_editor_drag();
    // Rewind and playback share one observation. A release/press between
    // their calls must not let both handlers claim different edges this frame.
    const bool space_down=key_down(VK_SPACE);
    cinematic_rewind::Directive reverse;
    if(g_rewind_ready.load(std::memory_order_acquire))
    {
        LARGE_INTEGER now{},frequency{};
        const double seconds=QueryPerformanceCounter(&now)&&QueryPerformanceFrequency(&frequency)&&frequency.QuadPart>0
            ?static_cast<double>(now.QuadPart)/static_cast<double>(frequency.QuadPart)
            :std::numeric_limits<double>::quiet_NaN();
        const bool active=*reinterpret_cast<volatile std::uint8_t *>(g_game_base+photo_mode_active_rva)==1;
        const bool ui_hidden=*reinterpret_cast<volatile std::uint8_t *>(g_game_base+photo_mode_ui_visible_rva)==0;
        // Reverse's hidden-UI gate is additional to the existing Space gate.
        // This callback runs outside animation gates and never renders or waits
        // for a future job. The coordinator maintains bounded copied requests.
        reverse=g_rewind_coordinator.update({g_camera_bookmark_session.snapshot().epoch,seconds,active,
            controls_allowed&&ui_hidden&&!focus_changed,key_down(VK_TAB),space_down,
            g_photo_playback.status()==2,active&&native_photo::strictly_frozen(g_game_base)});
    }
    if (g_photo_playback.after_update(g_game_base, before, controls_allowed, space_down,
                                     &release_photo_overrides,reverse.pause_requested,
                                     reverse.allow_space_toggle&&!g_cutscene_photo_key.owns_hidden_session(),
                                     &prepare_photo_resume,&commit_photo_resume))
        reshade::log::message(reshade::log::level::info, g_photo_playback.status() == 2
            ? "Uncharted Photo Playback: playing; native Photo Mode and manual camera remain active."
            : "Uncharted Photo Playback: paused.");
    // Override release may have waited for consumers while a native exit
    // revoked this callback. Never republish frozen ownership after that exit.
    if(!scope)return;
    g_body_pose.synchronize(&native_photo_callback::authorized);
    if(!scope)return;
    const auto placement_owner = g_body_pose.owner_snapshot();
    const auto placement_camera = g_camera_bookmark_session.snapshot();
    native_player_placement::OwnerIdentity placement_identity{};
    if (placement_camera.available && placement_camera.has_camera)
        placement_identity = {placement_owner.indirect, placement_owner.player, placement_owner.animation,
            placement_owner.data, placement_owner.skeleton, placement_owner.hierarchy, placement_owner.generation};
    // Whole-character position has the camera/Photo session lifetime, separate
    // from individual pose selection. All UI requests are consumed here.
    g_player_placement.synchronize(placement_identity, placement_camera.epoch,&native_photo_callback::authorized);
    g_native_taa.synchronize_photo_session();
    const bool photo_active = *reinterpret_cast<volatile std::uint8_t *>(g_game_base + photo_mode_active_rva) == 1;
    if (g_native_taa_key.update(photo_active, controls_allowed, key_down(VK_F7)))
    {
        const auto status = g_native_taa.toggle_in_photo_mode();
        reshade::log::message(reshade::log::level::info,
            status == native_taa::Status::native_off ? "Uncharted native TAA: off during Photo Mode." :
            status == native_taa::Status::native_on ? "Uncharted native TAA: on." :
            "Uncharted native TAA: F7 bypassed; DLSS/DLAA/FSR or session state is unchanged.");
    }
}

struct ThreadSuspension
{
    struct CodeRange { std::uintptr_t address; std::size_t size; };
    enum class ThreadState { open, suspended, terminated };
    std::array<HANDLE, 512> handles = {};
    std::array<DWORD, 512> thread_ids = {};
    std::array<ThreadState, 512> states = {};
    std::size_t count = 0;

    static bool has_exited(HANDLE thread)
    {
        DWORD exit_code = STILL_ACTIVE;
        return GetExitCodeThread(thread, &exit_code) != FALSE && exit_code != STILL_ACTIVE;
    }

    bool suspend_other_threads()
    {
        const DWORD process_id = GetCurrentProcessId();
        const DWORD current_thread_id = GetCurrentThreadId();
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snapshot == INVALID_HANDLE_VALUE)
            return false;
        THREADENTRY32 entry = {};
        entry.dwSize = sizeof(entry);
        if (Thread32First(snapshot, &entry) == FALSE)
        {
            CloseHandle(snapshot);
            return false;
        }
        do
        {
            if (entry.th32OwnerProcessID == process_id && entry.th32ThreadID != current_thread_id)
            {
                if (count == handles.size())
                {
                    CloseHandle(snapshot);
                    close_all();
                    return false;
                }
                HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION,
                                           FALSE, entry.th32ThreadID);
                if (thread == nullptr)
                {
                    CloseHandle(snapshot);
                    close_all();
                    return false;
                }
                thread_ids[count] = entry.th32ThreadID;
                handles[count++] = thread;
            }
        } while (Thread32Next(snapshot, &entry) != FALSE);
        const bool complete = GetLastError() == ERROR_NO_MORE_FILES;
        CloseHandle(snapshot);
        if (!complete)
        {
            close_all();
            return false;
        }
        for (std::size_t index = 0; index < count; ++index)
        {
            if (SuspendThread(handles[index]) == static_cast<DWORD>(-1))
            {
                // A snapshot may outlive a terminating worker. Only the open
                // handle's proven exit status permits skipping it; a missing
                // handle or an unreadable/still-active status never does.
                if (has_exited(handles[index]))
                {
                    states[index] = ThreadState::terminated;
                    continue;
                }
                resume_all();
                return false;
            }
            states[index] = ThreadState::suspended;
        }
        // A worker can be created after the first snapshot but before its
        // creator is stopped. Reject an incomplete set rather than patch with
        // that worker still running. No newly observed thread is adopted here.
        if (!enrollment_complete())
        {
            resume_all();
            return false;
        }
        return true;
    }

    bool enrollment_complete() const
    {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return false;
        THREADENTRY32 entry = {};
        entry.dwSize = sizeof(entry);
        if (Thread32First(snapshot, &entry) == FALSE)
        {
            CloseHandle(snapshot);
            return false;
        }
        const DWORD process_id = GetCurrentProcessId();
        const DWORD current_thread_id = GetCurrentThreadId();
        do
        {
            if (entry.th32OwnerProcessID == process_id && entry.th32ThreadID != current_thread_id)
            {
                const auto known = std::find(thread_ids.begin(), thread_ids.begin() + count, entry.th32ThreadID);
                // A terminated handle cannot establish ownership of a visible
                // record with its old ID: Windows may already have reused it.
                if (known == thread_ids.begin() + count ||
                    states[static_cast<std::size_t>(known - thread_ids.begin())] == ThreadState::terminated)
                {
                    CloseHandle(snapshot);
                    return false;
                }
            }
        } while (Thread32Next(snapshot, &entry) != FALSE);
        const bool complete = GetLastError() == ERROR_NO_MORE_FILES;
        CloseHandle(snapshot);
        return complete;
    }

    template <std::size_t Size>
    bool instruction_pointers_clear(const std::array<CodeRange, Size> &ranges) const
    {
        for (std::size_t index = 0; index < count; ++index)
        {
            if (states[index] == ThreadState::terminated) continue;
            if (states[index] != ThreadState::suspended) return false;
            CONTEXT context = {};
            context.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(handles[index], &context) == FALSE)
            {
                if (has_exited(handles[index])) continue;
                return false;
            }
            // Never resume in bytes that were part of the old instruction
            // stream. A later startup attempt is safer than relocating an
            // arbitrary partially executed native prologue or branch. This
            // startup remains inactive if a restart is required to retry.
            for (const auto &range : ranges)
                if (context.Rip >= range.address && context.Rip - range.address < range.size)
                    return false;
        }
        return true;
    }

    void resume_all()
    {
        for (std::size_t index = 0; index < count; ++index)
            if (states[index] == ThreadState::suspended)
            {
                ResumeThread(handles[index]);
                states[index] = ThreadState::open;
            }
        close_all();
    }

    void close_all()
    {
        for (std::size_t index = 0; index < count; ++index)
        {
            CloseHandle(handles[index]);
            handles[index] = nullptr;
            states[index] = ThreadState::open;
        }
        count = 0;
    }

    ~ThreadSuspension()
    {
        resume_all();
    }
};

void make_absolute_jump(std::uint8_t *destination, const void *target)
{
    destination[0] = 0xFF;
    destination[1] = 0x25;
    std::memset(destination + 2, 0, 4);
    std::memcpy(destination + 6, &target, sizeof(target));
}

template <std::size_t Size>
bool matches_bytes(std::uintptr_t rva, const std::uint8_t (&expected)[Size])
{
    return std::memcmp(reinterpret_cast<const void *>(g_game_base + rva), expected, Size) == 0;
}

bool install_camera_hooks(std::size_t image_size,bool hash_verified)
{
    const auto read_code=[](std::uintptr_t address,void *out,std::size_t size)
    {
        SIZE_T copied=0;
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(address),
            out,size,&copied)!=FALSE&&copied==size;
    };
    native_focus_pause::Patch focus_patch;
    if(!native_focus_pause::prepare(g_game_base,image_size,hash_verified,read_code,focus_patch))return false;
    auto *photo_update = reinterpret_cast<std::uint8_t *>(g_game_base + photo_mode_update_rva);
    auto **manual_slot = reinterpret_cast<void **>(g_game_base + manual_camera_vtable_slot_rva);
    auto *expected_manual = reinterpret_cast<void *>(g_game_base + manual_camera_update_rva);
    const auto camera_sites_valid=[&]
    {
        return !(std::memcmp(photo_update, expected_photo_update_prologue.data(), expected_photo_update_prologue.size()) != 0 ||
        *manual_slot != expected_manual ||
        !matches_bytes(camera_manager_getter_rva, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30}) ||
        !matches_bytes(enable_manual_camera_rva, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x70}) ||
        !matches_bytes(disable_manual_camera_rva, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20}) ||
        !matches_bytes(manual_camera_update_rva, {0x40, 0x55, 0x53, 0x57, 0x41, 0x55}) ||
        !matches_bytes(0xC15F58, {0x0F, 0x94, 0x05, 0x2E, 0xC6, 0x2A, 0x03}) ||
        !matches_bytes(0xC19A1D, {0xC6, 0x05, 0x6F, 0x8B, 0x2A, 0x03, 0x01}) ||
        !matches_bytes(0xC1AEB8, {0x44, 0x38, 0x3D, 0xD4, 0x76, 0x2A, 0x03}) ||
        !matches_bytes(0x288FF7, {0x80, 0x3D, 0x8E, 0x95, 0xC3, 0x03, 0x00}) ||
        !matches_bytes(0x28903E, {0x80, 0x3D, 0x47, 0x95, 0xC3, 0x03, 0x00}) ||
        !matches_bytes(0xC15611, {0xE8, 0xBA, 0x26, 0xC2, 0x00, 0x84, 0xC0, 0x74, 0x0D}) ||
        !matches_bytes(0xC156B0, {0xE8, 0x1B, 0x26, 0xC2, 0x00, 0x0F, 0xB6, 0xC0}));
    };
    if(!camera_sites_valid())return false;
    // Engine callbacks remain installed until process exit. Pin before any
    // callback is published; an unsuccessful pin must leave native code intact.
    HMODULE pinned_module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&photo_mode_update_hook), &pinned_module))
        return false;
    constexpr std::size_t jump_size = 14;
    constexpr std::size_t trampoline_size = expected_photo_update_prologue.size() + jump_size;
    auto *trampoline = static_cast<std::uint8_t *>(VirtualAlloc(
        nullptr, trampoline_size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (trampoline == nullptr)
        return false;
    std::memcpy(trampoline, expected_photo_update_prologue.data(), expected_photo_update_prologue.size());
    make_absolute_jump(trampoline + expected_photo_update_prologue.size(),
                       photo_update + expected_photo_update_prologue.size());
    if (!FlushInstructionCache(GetCurrentProcess(), trampoline, trampoline_size))
    {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    g_photo_update_trampoline = trampoline;
    g_original_photo_mode_update = reinterpret_cast<PhotoModeUpdate>(trampoline);
    g_original_manual_camera_update = reinterpret_cast<ManualCameraUpdate>(expected_manual);
    g_get_camera_manager = reinterpret_cast<GetCameraManager>(g_game_base + camera_manager_getter_rva);
    g_enable_manual_camera = reinterpret_cast<SetManualCamera>(g_game_base + enable_manual_camera_rva);
    g_disable_manual_camera = reinterpret_cast<SetManualCamera>(g_game_base + disable_manual_camera_rva);
    const auto discard_originals=[&]
    {
        VirtualFree(trampoline, 0, MEM_RELEASE);
        g_photo_update_trampoline = nullptr;
        g_original_photo_mode_update = nullptr;
        g_original_manual_camera_update = nullptr;
        g_get_camera_manager = nullptr;
        g_enable_manual_camera = nullptr;
        g_disable_manual_camera = nullptr;
    };
    ThreadSuspension suspension;
    if (!suspension.suspend_other_threads())
    {
        discard_originals();
        return false;
    }
    // Only these two call sites query the native Q/E roll bindings. Returning
    // false here leaves the roll slider, menu, controller and other actions
    // intact. Suppressing a shared keyboard-mode flag would affect unrelated
    // Photo Mode behavior. Q/E must belong solely to vertical freecam movement.
    auto *roll_decrement = reinterpret_cast<std::uint8_t *>(g_game_base + 0xC15611);
    auto *roll_increment = reinterpret_cast<std::uint8_t *>(g_game_base + 0xC156B0);
    constexpr std::array<std::uint8_t, 5> no_roll_key = {0x31, 0xC0, 0x90, 0x90, 0x90};
    DWORD photo_protection = 0;
    DWORD roll_protection = 0;
    DWORD playback_protection = 0;
    DWORD focus_protection = 0;
    DWORD manual_protection = 0;
    auto *focus_operand=reinterpret_cast<std::uint8_t *>(focus_patch.address);
    auto *playback_predicates = reinterpret_cast<std::uint8_t *>(g_game_base + 0x288FF7);
    constexpr std::size_t playback_region_size = 0x289045 - 0x288FF7;
    const std::size_t roll_region_size = static_cast<std::size_t>(roll_increment - roll_decrement) + no_roll_key.size();
    const std::array<ThreadSuspension::CodeRange,6> modified_instructions = {{
        {reinterpret_cast<std::uintptr_t>(photo_update), expected_photo_update_prologue.size()},
        {reinterpret_cast<std::uintptr_t>(roll_decrement), no_roll_key.size()},
        {reinterpret_cast<std::uintptr_t>(roll_increment), no_roll_key.size()},
        {g_game_base + 0x288FF7, 7},
        {g_game_base + 0x28903E, 7},
        {focus_patch.address - 1, 2},
    }};
    // Revalidate with other native threads suspended. No code is written
    // unless every signature and every target protection change succeeds.
    const bool focus_valid=suspension.instruction_pointers_clear(modified_instructions)&&
        camera_sites_valid()&&native_focus_pause::prepare(g_game_base,image_size,hash_verified,read_code,focus_patch);
    const bool photo_writable = focus_valid && VirtualProtect(photo_update, expected_photo_update_prologue.size(),
                                               PAGE_EXECUTE_READWRITE, &photo_protection) != FALSE;
    const bool roll_writable = photo_writable && VirtualProtect(roll_decrement, roll_region_size,
                                               PAGE_EXECUTE_READWRITE, &roll_protection) != FALSE;
    const bool playback_writable = roll_writable && VirtualProtect(playback_predicates, playback_region_size,
                                               PAGE_EXECUTE_READWRITE, &playback_protection) != FALSE;
    const bool focus_writable=playback_writable && VirtualProtect(focus_operand,1,
                                               PAGE_EXECUTE_READWRITE,&focus_protection)!=FALSE;
    const bool installed=focus_writable && VirtualProtect(manual_slot,sizeof(*manual_slot),
                                               PAGE_READWRITE,&manual_protection)!=FALSE;
    if (installed)
    {
        std::array<std::uint8_t, expected_photo_update_prologue.size()> patch = {};
        patch.fill(0x90);
        make_absolute_jump(patch.data(), reinterpret_cast<void *>(&photo_mode_update_hook));
        std::memcpy(photo_update, patch.data(), patch.size());
        std::memcpy(roll_decrement, no_roll_key.data(), no_roll_key.size());
        std::memcpy(roll_increment, no_roll_key.data(), no_roll_key.size());
        *focus_operand=focus_patch.replacement;
        // Publish both callbacks only after every target is writable, while
        // other native threads are stopped. Failure paths never expose a hook
        // whose original function or trampoline is about to be discarded.
        *manual_slot=reinterpret_cast<void *>(&manual_camera_update_hook);
        // ClockManager independently owns a second Photo Mode pause. Let its
        // existing state transitions follow Photo Mode's pause-ownership flag,
        // so it releases/reacquires that second pause and audio itself. All
        // menu, loading and focus conditions in these predicates stay intact.
        const std::int32_t first_displacement = 0x03C39595;
        const std::int32_t second_displacement = 0x03C3954E;
        std::memcpy(playback_predicates + 2, &first_displacement, sizeof(first_displacement));
        std::memcpy(playback_predicates + (0x28903E - 0x288FF7) + 2,
                    &second_displacement, sizeof(second_displacement));
        FlushInstructionCache(GetCurrentProcess(), photo_update, patch.size());
        FlushInstructionCache(GetCurrentProcess(), roll_decrement, roll_region_size);
        FlushInstructionCache(GetCurrentProcess(), playback_predicates, playback_region_size);
        FlushInstructionCache(GetCurrentProcess(), focus_operand, 1);
        DWORD discarded = 0;
        VirtualProtect(manual_slot,sizeof(*manual_slot),manual_protection,&discarded);
    }
    if(focus_writable)
    {
        DWORD discarded = 0;
        VirtualProtect(focus_operand,1,focus_protection,&discarded);
    }
    if(playback_writable)
    {
        DWORD discarded = 0;
        VirtualProtect(playback_predicates, playback_region_size, playback_protection, &discarded);
    }
    if (roll_writable)
    {
        DWORD discarded = 0;
        VirtualProtect(roll_decrement, roll_region_size, roll_protection, &discarded);
    }
    if (photo_writable)
    {
        DWORD discarded = 0;
        VirtualProtect(photo_update, expected_photo_update_prologue.size(), photo_protection, &discarded);
    }
    suspension.resume_all();
    if (!installed)
    {
        discard_originals();
        return false;
    }
    return true;
}

bool on_reshade_open_overlay(reshade::api::effect_runtime *, bool open, reshade::api::input_source)
{
    g_reshade_overlay_open.store(open, std::memory_order_release);
    g_overlay_camera_input.publish({});
    g_camera_switch.toggle.suppress();
    if(!open)g_camera_switch.capture.cancel();
    if (open){g_action_camera.request_cutscene_hold(0);raw_mouse::consume(false);}
    return false;
}

bool save_boolean_setting(const wchar_t *section, const wchar_t *key, bool value)
{
    const auto *path = configuration_path();
    return path &&
        WritePrivateProfileStringW(section, key, value ? L"1" : L"0", path) != FALSE;
}

void save_section_order_if_changed()
{
    if(!g_sections.take_changed())return;
    const auto *path = configuration_path();
    const auto value=photo_studio_sections::serialize(g_sections.order());
    g_section_order_save_failed=!path||
        WritePrivateProfileStringW(L"PhotoStudio",L"SectionOrder",value.c_str(),path)==FALSE;
    if(g_section_order_save_failed)reshade::log::message(reshade::log::level::error,
        "Photo Studio: section order applied for this session but the INI could not be saved.");
}

bool save_lockpick_camera_controls(const Configuration &configuration)
{
    const bool view_saved = save_boolean_setting(L"LockpickingCamera", L"RearThreeQuarter", configuration.lockpick_rear_camera);
    const bool side_saved = save_boolean_setting(L"LockpickingCamera", L"OppositeSide", configuration.lockpick_opposite_side);
    return view_saved && side_saved;
}

bool save_ledge_camera_controls(const Configuration &configuration)
{
    const bool view_saved = save_boolean_setting(L"LedgeCamera", L"RearThreeQuarter", configuration.ledge_rear_camera);
    const bool side_saved = save_boolean_setting(L"LedgeCamera", L"OppositeSide", configuration.ledge_opposite_side);
    const auto *path = configuration_path();
    wchar_t value[16]{};
    _snwprintf_s(value, _countof(value), _TRUNCATE, L"%d", configuration.ledge_vertical_percent);
    const bool sensitivity_saved = path &&
        WritePrivateProfileStringW(L"LedgeCamera", L"VerticalSensitivityPercent", value, path) != FALSE;
    return view_saved && side_saved && sensitivity_saved;
}

bool save_aiming_camera_controls(const Configuration &configuration)
{
    const bool view_saved = save_boolean_setting(L"AimingCamera", L"ReferenceView", configuration.aiming_reference_camera);
    const bool bob_saved = save_boolean_setting(L"AimingCamera", L"ReduceWalkingBob", configuration.reduce_aiming_bob);
    return view_saved && bob_saved;
}

bool save_interaction_camera_controls(const Configuration &configuration)
{
    const bool levers = save_boolean_setting(L"InteractionCamera",L"LeverRearView",configuration.lever_rear_camera);
    const bool map = save_boolean_setting(L"InteractionCamera",L"MapRearView",configuration.map_rear_camera);
    const auto *path = configuration_path();
    wchar_t value[16]{};
    _snwprintf_s(value,_countof(value),_TRUNCATE,L"%d",configuration.lever_camera_side);
    const bool side = path &&
        WritePrivateProfileStringW(L"InteractionCamera",L"LeverSide",value,path)!=FALSE;
    const bool phone = save_boolean_setting(L"InteractionCamera",L"PhoneRearView",configuration.phone_rear_camera);
    return levers && map && phone && side;
}

bool save_camera_controls(const Configuration &configuration)
{
    const auto *path = configuration_path();
    if (!path)
        return false;
    auto write_float = [&path](const wchar_t *key, float value) {
        wchar_t text[64] = {};
        _snwprintf_s(text, _countof(text), _TRUNCATE, L"%.8g", value);
        return WritePrivateProfileStringW(L"FreeCamera", key, text, path) != FALSE;
    };
    // Preserve the INI's other options and comments. Report any failed write;
    // the live controls remain usable even when the file cannot be saved.
    bool saved = write_float(L"MovementSpeed", configuration.movement_speed);
    saved = write_float(L"VerticalSpeedMultiplier", configuration.vertical_speed_multiplier) && saved;
    saved = write_float(L"BoostMultiplier", configuration.boost_multiplier) && saved;
    saved = write_float(L"MouseSensitivity", configuration.mouse_sensitivity) && saved;
    saved = (WritePrivateProfileStringW(L"FreeCamera", L"InvertVerticalKeys",
        configuration.invert_vertical_keys ? L"1" : L"0", path) != FALSE) && saved;
    saved = save_lockpick_camera_controls(configuration) && saved;
    saved = save_ledge_camera_controls(configuration) && saved;
    saved = save_aiming_camera_controls(configuration) && saved;
    saved = save_interaction_camera_controls(configuration) && saved;
    saved = save_boolean_setting(L"ActionCamera",L"OriginalCameraForOtherOutfits",configuration.original_camera_other_outfits) && saved;
    return saved;
}

void draw_upscaler_controls()
{
    ImGui::TextUnformatted("Upscaler");
    static constexpr const char *choices=
        "Automatic - detect once\0NVIDIA DLSS / DLAA - preset K\0AMD FSR 4/3.1 auto\0"
        "AMD FSR 3.1 - disable FSR 4\0";
    int selected=static_cast<int>(g_upscaler.requested());
    static bool save_failed=false;
    if(ImGui::Combo("GPU / upscaler override",&selected,choices))
    {
        const auto choice=static_cast<upscaler_policy::Selection>(selected);
        save_failed=!g_upscaler.select(choice);
        g_configuration.dlaa=true;
        save_failed=!save_boolean_setting(L"ImageQuality",L"DLAA",true)||save_failed;
        if(g_dlaa.ready())g_dlaa.request(true);
    }
    const auto effective=g_upscaler.effective();
    if(effective==upscaler_policy::Selection::automatic)
        ImGui::TextWrapped("Waiting for a supported NVIDIA or AMD render device. You can choose either backend manually.");
    else
        ImGui::TextWrapped("Selected: %s",upscaler_policy::label(effective));
    ImGui::TextWrapped("Detection is saved after the first supported render device. Manual overrides are retained and can correct a hybrid-GPU or detection edge case.");
    if(g_upscaler.restart_required())ImGui::TextWrapped("Restart the game once to load the newly selected backend. Resolution changes apply live.");
    if(save_failed || g_upscaler.save_failed())ImGui::TextWrapped("The upscaler preference could not be saved. Check INI write access.");
    ImGui::Separator();
}

void draw_image_quality_controls(reshade::api::effect_runtime *runtime)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Image quality");
    bool maximum_shadows=g_shadow_resolution.requested();
    static bool shadows_save_failed=false;
    ImGui::BeginDisabled(!g_shadow_resolution.ready());
    if(ImGui::Checkbox("High-quality environmental shadows",&maximum_shadows))
    {
        g_shadow_resolution.request(maximum_shadows);
        shadows_save_failed=!save_boolean_setting(L"ImageQuality",L"HighQualityEnvironmentalShadows",maximum_shadows);
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("Sharper sunlight shadows with fewer distance cutoffs. In U4, extends close-cascade coverage by up to 25%% and blends supported cascade transitions. Applies live and saves across restarts. Set Shadows to Ultra for the full effect. Uses more GPU time and memory.");
    bool character_shadows=g_shadow_resolution.character_requested();
    static bool character_shadows_save_failed=false;
    ImGui::BeginDisabled(!g_shadow_resolution.ready());
    if(ImGui::Checkbox("Sharper character shadows",&character_shadows))
    {
        g_shadow_resolution.request_character(character_shadows);
        character_shadows_save_failed=!save_boolean_setting(L"ImageQuality",L"HighQualityCharacterShadows",character_shadows);
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("Higher-resolution cast and contact shadows, including nearby scenery. Set Shadows to Ultra. Uses extra GPU time and memory; turn off if performance drops. Applies live and saves across restarts.");
    if(character_shadows_save_failed)ImGui::TextWrapped("Live character shadow choice changed, but saving failed. Check INI write access.");
    if(!g_shadow_resolution.ready())ImGui::TextWrapped("Sunlight shadow control is unavailable. See ReShade.log for the reason.");
    if(shadows_save_failed)ImGui::TextWrapped("Live shadow choice changed, but saving failed. Check INI write access.");
    ImGui::Separator();
    draw_upscaler_controls();
    g_dlss5.draw(runtime);
    if(g_game_target.load(std::memory_order_acquire)==supported_game::Target::lost_legacy)
    {
        bool highest_detail = g_chloe_model_detail.requested();
        static bool detail_save_failed = false;
        ImGui::BeginDisabled(!g_chloe_model_detail.ready());
        if (ImGui::Checkbox("Highest quality Chloe model", &highest_detail))
        {
            g_chloe_model_detail.request(highest_detail);
            detail_save_failed = !save_boolean_setting(L"ImageQuality", L"HighestQualityChloe", highest_detail);
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("Keeps Chloe's most detailed body and face through normal viewing distances, including gameplay and cutscenes. Your choice saves automatically and survives restarts. Distant and shadow detail stay automatic. May increase GPU load.");
        if (!g_chloe_model_detail.ready())
            ImGui::TextWrapped("Chloe model detail is unavailable. See ReShade.log for the reason.");
        if (detail_save_failed)
            ImGui::TextWrapped("Live choice changed, but saving failed. Check INI write access.");
        ImGui::Separator();
    }
    if (!g_dlaa.ready())
    {
        ImGui::TextUnformatted("Native AA controls unavailable. See ReShade.log for the reason.");
        return;
    }
    bool selected = g_dlaa.requested_native();
    static bool save_failed = false;
    static bool request_failed = false;
    if (ImGui::Checkbox("Use selected render resolution", &selected))
    {
        request_failed = !g_dlaa.request(selected);
        if (!request_failed)
        {
            g_configuration.dlaa=selected;
            const auto *path = configuration_path();
            save_failed = !path ||
                !WritePrivateProfileStringW(L"ImageQuality", L"DLAA", selected ? L"1" : L"0", path);
        }
    }
    ImGui::TextWrapped("Uses the same input scale for DLSS and FSR. At 100%%, NVIDIA uses DLAA and FSR uses Native AA. Lower values render fewer pixels and upscale to your output resolution. Turn this off to use the game's quality setting.");
    int preset=g_configuration.render_scale_preset;
    bool scale_changed=ImGui::Combo("Rendering resolution",&preset,"Native - 100%\0Quality - 67%\0Balanced - 58%\0Performance - 50%\0Custom\0");
    int custom=g_configuration.custom_render_percent;
    if(preset==4){
        scale_changed=ImGui::InputInt("Custom resolution (%)",&custom,1,5,ImGuiInputTextFlags_EnterReturnsTrue)||scale_changed;
        ImGui::TextUnformatted("Enter 1-100% and press Enter. Percentages apply to both width and height.");
    }
    if(scale_changed){
        custom=render_scale::clamp_percent(custom);
        const int percent=render_scale::percent(preset,custom);
        request_failed=!g_dlaa.set_render_percent(percent);
        if(!request_failed)request_failed=!g_dlaa.request(true);
        if(!request_failed){
            g_configuration.render_scale_preset=preset;g_configuration.custom_render_percent=custom;g_configuration.dlaa=true;
            const auto *path = configuration_path();
            save_failed=!path;
            if(!save_failed){
                save_failed=!render_scale::save(path,{preset,custom});
                save_failed=!WritePrivateProfileStringW(L"ImageQuality",L"DLAA",L"1",path)||save_failed;
            }
        }
    }
    const int percent=g_dlaa.render_percent();
    if(runtime){std::uint32_t width=0,height=0;runtime->get_screenshot_width_and_height(&width,&height);
        ImGui::Text("Selected input: %u x %u (%d%%) -> %u x %u",render_scale::dimension(width,percent),render_scale::dimension(height,percent),percent,width,height);}
    const auto refresh = g_dlaa.refresh_snapshot();
    if (request_failed)
        ImGui::TextUnformatted("The change could not be requested. See ReShade.log.");
    else if (refresh.last_request_failed())
        ImGui::TextUnformatted("The renderer could not apply this choice. Toggle it again to retry.");
    else if (refresh.pending())
        ImGui::TextUnformatted("Waiting for the next native renderer update.");
    else
        ImGui::TextUnformatted("Choice applied by the renderer.");
    if (save_failed)
        ImGui::TextUnformatted("Live choice changed, but saving failed. Check INI write access.");
    ImGui::TextUnformatted("DLSS / DLAA preset K is requested on each native NVIDIA creation.");
    if (ImGui::TreeNode("Image quality diagnostics"))
    {
        if(g_game_target.load()==supported_game::Target::uncharted4)
            ImGui::Text("U4 cascades: range %s | resolve %u | penumbra %u | replacements %llu | failures %llu",native_shadow_range::installed?"ready":"unavailable",
                shadow_cascade_blend::live_resolve.load(),shadow_cascade_blend::live_prepass.load(),static_cast<unsigned long long>(shadow_cascade_blend::bindings.load()),static_cast<unsigned long long>(shadow_cascade_blend::failures.load()));
        if(g_game_target.load(std::memory_order_acquire)==supported_game::Target::lost_legacy)
            ImGui::Text("Chloe detail records adjusted: %llu", static_cast<unsigned long long>(g_chloe_model_detail.applied()));
        dlaa_runtime::CreationReport report;
        if (g_dlaa.creation_snapshot(report) && report.observed)
        {
            ImGui::Text("Last creation: %u x %u -> %u x %u", report.input_width, report.input_height,
                report.output_width, report.output_height);
            ImGui::Text("Native result: 0x%08X | handle: %s", report.result, report.handle_created ? "created" : "absent");
            ImGui::TextUnformatted(report.preset_readback_mask == 0x3F ?
                "All six K parameters confirmed before creation." : "K parameter readback incomplete.");
        }
        else
            ImGui::TextUnformatted("No native upscaler creation observed yet.");
        if(g_game_target.load(std::memory_order_acquire)==supported_game::Target::lost_legacy)
        {
            const auto taa = g_native_taa.snapshot();
            ImGui::Text("Native TAA overrides: flag %lld | jitter %lld",
                static_cast<long long>(taa.flag_override_count), static_cast<long long>(taa.jitter_override_count));
        }
        ImGui::TreePop();
    }
}

void report_image_quality_creation()
{
    if (!g_dlaa.ready()) return;
    const auto refresh = g_dlaa.refresh_snapshot();
    const auto current = (std::max)(refresh.completed, refresh.failed);
    static std::atomic<dlaa_refresh::Ticket> reported = 0;
    auto previous = reported.load(std::memory_order_relaxed);
    if (current <= previous) return;
    dlaa_runtime::CreationReport creation;
    if (!g_dlaa.creation_snapshot(creation) ||
        !reported.compare_exchange_strong(previous, current, std::memory_order_relaxed)) return;
    char message[256] = {};
    _snprintf_s(message, sizeof(message), _TRUNCATE,
        "Uncharted image quality: last observed NGX creation %ux%u -> %ux%u; result 0x%08X; handle %s; K parameter mask 0x%02X.",
        creation.input_width, creation.input_height, creation.output_width, creation.output_height,
        creation.result, creation.handle_created ? "created" : "absent", creation.preset_readback_mask);
    reshade::log::message(reshade::log::level::info, message);
}

void draw_chloe_reattach_button()
{
    const auto placement = g_player_placement.snapshot();
    ImGui::BeginDisabled(!placement.installed || !placement.available || !game_is_foreground());
    if (ImGui::Button("Reattach Chloe necklace and hair wig", ImVec2(-1.0f, 0)))
        g_player_placement.request_reattach(placement.epoch);
    ImGui::EndDisabled();
}

void draw_body_pose_controls(reshade::api::effect_runtime *runtime)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Chloe body poses");
    const auto pose = g_body_pose.snapshot();
    if (!pose.installed)
    {
        ImGui::TextWrapped("%s", g_body_pose.error());
        return;
    }
    ImGui::BeginDisabled();
    ImGui::Button("Chloe Buttocks Volume Preservation Fix (retired)");
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Retired. Chloe uses her original deformation in Photo Mode, gameplay and cutscenes.");
    ImGui::TextWrapped("Freeze the scene in Photo Mode to choose a pose. Space releases the pose before playing.");
    const char *label = pose.selected >= 0 && static_cast<std::size_t>(pose.selected) < std::size(body_pose::library::entries)
        ? body_pose::library::entries[pose.selected].label : "Native animation";
    ImGui::TextUnformatted("Full-body pose");
    static char pose_search[128]{};
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##pose_search","Search poses (standing, kneeling, hands...)",pose_search,sizeof(pose_search));
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##full_body_pose", label, ImGuiComboFlags_HeightLarge))
    {
        std::size_t matches=0;
        for (std::size_t index = 0; index < std::size(body_pose::library::entries); ++index)
        {
            // Keep the stable backing indices for existing saved edits, but
            // offer only female/unisex source variants in Chloe's picker.
            if(!pose_preview::catalog::entries[index].visible)continue;
            if(!pose_preview::matches(body_pose::library::entries[index].label,pose_search)&&
                !pose_preview::matches(pose_preview::catalog::entries[index].original_name,pose_search))continue;
            ++matches;
            const bool selected = pose.selected == static_cast<int>(index);
            ImGui::BeginDisabled(!pose.frozen);
            if (ImGui::Selectable(body_pose::library::entries[index].label, selected))
                g_pose_editor_panel.select_base(g_body_pose,index,pose.epoch);
            ImGui::EndDisabled();
            g_pose_editor_panel.hover_pose(runtime,g_pose_previews,index,body_pose::library::entries[index].label);
            if (selected) ImGui::SetItemDefaultFocus();
        }
        if(!matches)ImGui::TextUnformatted("No matching poses.");
        ImGui::EndCombo();
    }
    else if(pose.selected>=0)
        g_pose_editor_panel.hover_pose(runtime,g_pose_previews,std::size_t(pose.selected),label);
    ImGui::TextUnformatted("Hover a pose to see its preview. Your saved edits use their own body thumbnails.");
    g_pose_editor_panel.draw_saved_choices(g_body_pose,pose,runtime,g_pose_previews);
    ImGui::BeginDisabled(pose.selected < 0);
    if (ImGui::Button("Release pose")) g_body_pose.request_release();
    ImGui::EndDisabled();
    draw_chloe_reattach_button();
    if (!pose.frozen) ImGui::TextWrapped("Pose selection is available only for frozen Chloe in Photo Mode.");
    const auto cloth_physics = g_cloth_pose.physics_snapshot();
    if (cloth_physics.installed)
        ImGui::TextWrapped("Hair and necklace settle automatically after a pose change. Clothing follows the body pose.");
    else
        ImGui::TextWrapped("Hair and necklace adjustment is unavailable for this session.");
    if (ImGui::TreeNode("Pose diagnostics"))
    {
        ImGui::Text("Native phase: %u | observed: %llu", pose.last_phase, static_cast<unsigned long long>(pose.observed));
        ImGui::Text("Body phase: %u (%llu) | finger phase: %u (%llu)", pose.base_phase,
                    static_cast<unsigned long long>(pose.observed_base), pose.finger_phase,
                    static_cast<unsigned long long>(pose.observed_fingers));
        ImGui::Text("Produced: %llu | consumed: %llu | suppressed: %llu",
                    static_cast<unsigned long long>(pose.produced), static_cast<unsigned long long>(pose.evaluated),
                    static_cast<unsigned long long>(pose.suppressed));
        ImGui::Text("Command result: %d | session: %u", static_cast<int>(pose.last_edit), pose.epoch);
        ImGui::Text("Native skipped: %llu | restored: %llu | cached phase: %llu",
                    static_cast<unsigned long long>(pose.native_skipped),
                    static_cast<unsigned long long>(pose.restored),
                    static_cast<unsigned long long>(pose.cached_phase));
        const auto cloth = g_cloth_pose.snapshot();
        ImGui::Text("Attachment capture: %llu | rejected: %llu | segments: %02X",
                    static_cast<unsigned long long>(cloth.captured),
                    static_cast<unsigned long long>(cloth.rejected), cloth.segment_mask);
        ImGui::Text("Verified body: %llu | followers: %llu | rejected: %llu | children: %X",
                    static_cast<unsigned long long>(cloth.verified_base),
                    static_cast<unsigned long long>(cloth.followers_applied),
                    static_cast<unsigned long long>(cloth.followers_rejected), cloth.child_mask);
        ImGui::Text("Physics steps: %llu | resets: %llu | collision reads: %llu",
                    static_cast<unsigned long long>(cloth_physics.local_steps),
                    static_cast<unsigned long long>(cloth_physics.reset_steps),
                    static_cast<unsigned long long>(cloth_physics.collider_reads));
        ImGui::Text("Update/post/kick: %llu / %llu / %llu | zero-time queries: %llu",
                    static_cast<unsigned long long>(cloth_physics.update_calls),
                    static_cast<unsigned long long>(cloth_physics.post_calls),
                    static_cast<unsigned long long>(cloth_physics.kick_calls),
                    static_cast<unsigned long long>(cloth_physics.zero_time_queries));
        if (cloth_physics.rejected)
            ImGui::Text("Physics rejected: %llu | last missing joint: %d",
                        static_cast<unsigned long long>(cloth_physics.rejected), cloth_physics.missing_joint);
        ImGui::TreePop();
    }
}

void draw_saved_gaze_targets()
{
    const auto session = g_camera_bookmark_session.snapshot();
    const auto views = g_camera_bookmarks.list(session.context.level_key);
    ImGui::BeginDisabled(!session.has_camera);
    bool separate=session.separate_eyes;
    if(ImGui::Checkbox("Separate targets for each eye",&separate))
        g_camera_bookmark_session.separate_eyes(separate,session.epoch);
    for(unsigned eye=0;eye<(session.separate_eyes?2u:1u);++eye)
    {
        const auto id=eye?session.right_gaze_id:session.gaze_id;
        const auto &name=eye?session.right_gaze_name:session.gaze_name;
        const char *label=id?name.c_str():"Current moving camera";
        ImGui::PushID(static_cast<int>(eye));
        ImGui::TextUnformatted(session.separate_eyes?(eye?"Right eye target":"Left eye target"):"Both eyes target");
        ImGui::SetNextItemWidth(-1.0f);
        if(ImGui::BeginCombo("##saved_gaze_target",label,ImGuiComboFlags_HeightLarge))
        {
            if(ImGui::Selectable("Current moving camera",id==0))
                g_camera_bookmark_session.choose_gaze(std::nullopt,session.epoch,eye);
            for(const auto &view:views)
            {
                ImGui::PushID(view.name.c_str());
                if(ImGui::Selectable(view.name.c_str(),id==view.id))
                    g_camera_bookmark_session.choose_gaze(view,session.epoch,eye);
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("Choose the moving camera or a named view saved in the Camera tab. Each eye keeps its natural turning limit.");
}

void draw_eye_gaze_controls()
{
    ImGui::Separator();
    ImGui::TextUnformatted("Chloe eyes");
    const auto gaze = g_eye_gaze.snapshot();
    if (!gaze.installed)
    {
        ImGui::TextWrapped("%s", g_eye_gaze.error());
        return;
    }
    bool enabled = gaze.enabled;
    ImGui::BeginDisabled(!gaze.frozen);
    if (ImGui::Checkbox("Look at camera", &enabled))
        g_eye_gaze.request(enabled, gaze.epoch);
    ImGui::EndDisabled();
    draw_saved_gaze_targets();
    ImGui::BeginDisabled(!gaze.enabled);
    if (ImGui::Button("Reset gaze")) g_eye_gaze.request_reset();
    ImGui::EndDisabled();
    ImGui::TextWrapped("Reset gaze restores her original eye direction and keeps the body pose. Changing the native expression also updates its original gaze.");
    if (gaze.enabled && gaze.last_status == eye_gaze::Status::behind_head)
        ImGui::TextWrapped("The chosen target is behind her head. Choose a target in front of her face.");
    else if (gaze.enabled && gaze.last_status == eye_gaze::Status::clamped)
        ImGui::TextWrapped("Her eyes have reached their natural turning limit.");
    if (!gaze.frozen) ImGui::TextWrapped("Freeze the scene in Photo Mode to use eye tracking.");
    if (ImGui::TreeNode("Eye tracking diagnostics"))
    {
        ImGui::Text("Captured: %s | session: %u", gaze.captured ? "yes" : "no", gaze.epoch);
        ImGui::Text("Applied: %llu | rejected: %llu | consumers: %llu",
                    static_cast<unsigned long long>(gaze.applied),
                    static_cast<unsigned long long>(gaze.rejected),
                    static_cast<unsigned long long>(gaze.consumers));
        ImGui::Text("Native gaze updates: %llu | status: %d",
                    static_cast<unsigned long long>(gaze.rebased), static_cast<int>(gaze.last_status));
        ImGui::TreePop();
    }
}

void draw_expression_controls(reshade::api::effect_runtime *runtime)
{
    static const char *selection_message="";
    ImGui::TextUnformatted("Chloe expressions");
    const auto native=g_native_expressions_ready.load(std::memory_order_acquire)
        ? g_native_expressions.snapshot() : native_expression::Snapshot{};
    const auto expression = g_expressions.snapshot();
    ImGui::TextWrapped("Freeze the scene to choose an expression. Space restores her game expression before playing.");
    ImGui::TextUnformatted("Original Game Expressions");
    ImGui::BeginDisabled(!expression.frozen || native.pending || g_native_face_panel.pending() || g_face_diagnostic_pending);
    ImGui::SetNextItemWidth(-1.0f);
    const char *native_label=native.current_index>=0 && native.current_index<static_cast<int>(std::size(native_expression::choices))
        ? native_expression::choices[native.current_index].label : "Enter Photo Mode";
    const auto saved_label=g_native_face_panel.selected_name(expression.native_saved_id);
    if(ImGui::BeginCombo("##original_game_expression",saved_label?saved_label->c_str():native_label,ImGuiComboFlags_HeightLarge))
    {
        ImGui::BeginDisabled(!native.available);
        for(std::size_t index=0;index<std::size(native_expression::choices);++index)
        {
            const bool selected=!expression.native_saved_id&&native.current_index==static_cast<int>(index);
            if(ImGui::Selectable(native_expression::choices[index].label,selected))
                selection_message=g_native_expressions.request(static_cast<int>(index),native.epoch)
                    ? "" : "The frozen face changed. Choose the expression again.";
            if(selected)ImGui::SetItemDefaultFocus();
        }
        ImGui::EndDisabled();
        g_native_face_panel.draw_choices(runtime,g_pose_previews,g_expressions,&cancel_pending_native_expression);
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    g_native_face_panel.preview_selected(runtime,g_pose_previews,expression.native_saved_id);
    if (!expression.installed)
    {
        ImGui::TextWrapped("Custom expressions are unavailable in this session.");
        return;
    }
    const char *label = expression.selected >= 0 &&
        static_cast<std::size_t>(expression.selected) < std::size(expression_pose::library::entries)
        ? expression_pose::library::entries[expression.selected].label : "Game expression";
    ImGui::Text("Expression library (%zu)",std::size(expression_pose::library::entries));
    static char expression_search[128]{};
    ImGui::SetNextItemWidth(-70.0f);
    ImGui::InputTextWithHint("##expression_search","Search expression or pack name",expression_search,sizeof(expression_search));
    ImGui::SameLine();if(ImGui::SmallButton("Clear##expression_search"))expression_search[0]=0;
    ImGui::BeginDisabled(!expression.frozen || native.pending || g_native_face_panel.pending());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##chloe_expression", label, ImGuiComboFlags_HeightLarge))
    {
        std::size_t matches=0;
        for (std::size_t index = 0; index < std::size(expression_pose::library::entries); ++index)
        {
            if(!pose_preview::matches(expression_pose::library::entries[index].label,expression_search)&&
                !pose_preview::matches(pose_preview::expressions::entries[index].original_name,expression_search))continue;
            ++matches;
            const bool selected = expression.selected == static_cast<int>(index);
            if (ImGui::Selectable(expression_pose::library::entries[index].label, selected))
            {
                cancel_pending_native_expression();
                const auto current=g_expressions.snapshot();
                selection_message=g_expressions.request(index,current.epoch)
                    ? "" : "The frozen face changed. Choose the expression again.";
            }
            if (selected) ImGui::SetItemDefaultFocus();
            g_pose_previews.hover_expression(runtime,index,expression_pose::library::entries[index].label);
        }
        if(!matches)ImGui::TextUnformatted("No matching expressions.");
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if(expression.selected>=0)
        g_pose_previews.hover_expression(runtime,std::size_t(expression.selected),label);
    ImGui::BeginDisabled(native.pending || (expression.selected < 0 && !expression.native_saved_id && !native.owns_choice));
    if (ImGui::Button("Reset expression"))
    {
        selection_message="";
        if(native.owns_choice)g_native_expressions.request(0,native.epoch);
        else g_expressions.request_reset();
    }
    ImGui::EndDisabled();
    if(*selection_message)ImGui::TextWrapped("%s",selection_message);
    g_tongue_panel.launcher(expression.frozen&&!native.pending);
    g_native_face_panel.draw(runtime,g_pose_previews,g_expressions,g_eye_gaze,g_face_diagnostic_pending,
        native.pending);
    ImGui::TextWrapped("Body poses and the eye target have their own controls in the Poses tab.");
    if (expression.invalidation!=expression_pose::Runtime::Invalidation::none)
        ImGui::TextWrapped("The expression was released because its frozen character state could not be verified. The reason is retained in diagnostics and the ReShade log.");
    if (ImGui::TreeNode("Expression diagnostics"))
    {
        ImGui::Text("Native selector: %d | session: %llu | status: %u",native.current_index,
            static_cast<unsigned long long>(native.epoch),static_cast<unsigned>(native.status));
        ImGui::Text("Session: %u | observed segments: %02X | applied: %02X", expression.epoch,
                    expression.observed_segments, expression.applied_segments);
        ImGui::Text("Consumers: %llu | applications: %llu | rejected: %llu",
                    static_cast<unsigned long long>(expression.consumers),
                    static_cast<unsigned long long>(expression.applied),
                    static_cast<unsigned long long>(expression.rejected));
        ImGui::Text("Saved wrinkle replay: %s | copies: %llu | rejected: %llu",
                    expression.material_hook?"ready":"unavailable",
                    static_cast<unsigned long long>(expression.material_copies),
                    static_cast<unsigned long long>(expression.material_rejected));
        if (expression.invalidation!=expression_pose::Runtime::Invalidation::none)
        {
            const auto &freeze=expression.freeze_failure;
            const auto &owner=expression.owner_failure;
            ImGui::Text("Release: %u | segment: %u | session: %u",static_cast<unsigned>(expression.invalidation),
                expression.invalidation_segment,expression.invalidation_epoch);
            ImGui::Text("Freeze check: %u | clock: %u | delta: %.9g | ticks: %lld | pauses: %d",
                static_cast<unsigned>(freeze.code),freeze.clock,freeze.delta,static_cast<long long>(freeze.ticks),freeze.pauses);
            ImGui::Text("Owner check: %u | address: %llX | actual: %llX | expected: %llX",
                static_cast<unsigned>(owner.code),static_cast<unsigned long long>(owner.address),
                static_cast<unsigned long long>(owner.actual),static_cast<unsigned long long>(owner.expected));
        }
        ImGui::BeginDisabled(!expression.frozen || native.pending || g_face_diagnostic_pending || g_native_face_panel.pending());
        if (ImGui::Button("Capture face diagnostic"))
        {
            g_face_diagnostic_pending=g_expressions.request_face_capture(expression.epoch);
            g_face_diagnostic_status=g_face_diagnostic_pending ? "Capturing one native animation update..." :
                "The frozen expression session changed. Try again.";
        }
        ImGui::EndDisabled();
        if (!g_face_diagnostic_status.empty())ImGui::TextWrapped("%s",g_face_diagnostic_status.c_str());
        ImGui::TextWrapped("Records original inputs and final facial results for troubleshooting. Partial detail groups are identified in the file.");
        ImGui::TreePop();
    }
}

void report_expression_invalidation()
{
    // One retained diagnostic per failure, never a per-consumer log or retry.
    static std::uint64_t reported=0;
    const auto state=g_expressions.snapshot();
    if (state.invalidation==expression_pose::Runtime::Invalidation::none)return;
    const auto event=(std::uint64_t{state.invalidation_epoch}<<32)|(std::uint64_t{state.invalidation_segment}<<8)|
        static_cast<unsigned>(state.invalidation);
    if (event==reported)return;
    reported=event;
    const auto &freeze=state.freeze_failure;const auto &owner=state.owner_failure;
    char text[768];
    std::snprintf(text,sizeof(text),
        "Uncharted expression release: reason=%u segment=%u epoch=%u freeze=%u clock=%u active=%u delta=%.9g ticks=%lld pauses=%d manager=%llX alias=%llX vtable=%llX owner=%u address=%llX width=%u actual=%llX expected=%llX",
        static_cast<unsigned>(state.invalidation),state.invalidation_segment,state.invalidation_epoch,
        static_cast<unsigned>(freeze.code),freeze.clock,freeze.active,freeze.delta,static_cast<long long>(freeze.ticks),freeze.pauses,
        static_cast<unsigned long long>(freeze.manager),static_cast<unsigned long long>(freeze.alias),
        static_cast<unsigned long long>(freeze.vtable),static_cast<unsigned>(owner.code),
        static_cast<unsigned long long>(owner.address),owner.width,static_cast<unsigned long long>(owner.actual),
        static_cast<unsigned long long>(owner.expected));
    reshade::log::message(reshade::log::level::warning,text);
}

void finish_face_diagnostic()
{
    if (!g_face_diagnostic_pending)return;
    const auto status=g_expressions.face_capture_status();
    if (status.state==native_face::State::queued || status.state==native_face::State::collecting)return;
    g_face_diagnostic_pending=false;
    const auto capture=g_expressions.face_capture_snapshot();
    if(status.state==native_face::State::invalid_data)
    {g_face_diagnostic_status=std::string(native_face::capture_failure_text(status.failure))+
        " Capture segment: "+std::to_string(status.failure_segment)+".";return;}
    if (!capture || (status.state!=native_face::State::partial && status.state!=native_face::State::complete))
    {g_face_diagnostic_status="Capture was cancelled because the native face or scene changed.";return;}
    const auto parent=g_camera_bookmark_path.parent_path();
    if (parent.empty()){g_face_diagnostic_status="The mod data directory is unavailable.";return;}
    const auto directory=parent/L"UnchartedPhotoModeFix.FaceDiagnostics";
    std::error_code error;
    std::filesystem::create_directories(directory,error);
    if (error){g_face_diagnostic_status="The face diagnostic directory could not be created.";return;}
    FILETIME time{};GetSystemTimeAsFileTime(&time);
    const auto stamp=(std::uint64_t{time.dwHighDateTime}<<32)|time.dwLowDateTime;
    const auto filename="face-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(stamp)+"-"+std::to_string(status.request_id)+".json";
    const auto result=native_face::write_diagnostic(directory/filename,*capture);
    g_face_diagnostic_status=result ? std::string(status.can_save() ? "Complete" : "Partial")+
        " diagnostic saved in UnchartedPhotoModeFix.FaceDiagnostics / "+filename : result.message;
}

void *invoke_expression_hierarchy(void *result, void *processing, eye_gaze::Runtime::Evaluator original)
{
    return g_expressions.invoke_hierarchy(result, processing, original);
}

void draw_camera_bookmarks()
{
    const auto session = g_camera_bookmark_session.snapshot();
    const auto views = g_camera_bookmarks.list(session.context.level_key);
    static std::uint64_t selected_id = 0, observed_epoch = 0;
    static char new_name[camera_bookmarks::name_limit+1] = {};
    static char rename_text[camera_bookmarks::name_limit+1] = {};
    const auto selected = [&]() -> std::optional<camera_bookmarks::View>
    {
        for (const auto &view : views) if (view.id == selected_id) return view;
        return std::nullopt;
    };
    if (observed_epoch != session.epoch || (selected_id ? !selected() : !views.empty()))
    {
        observed_epoch = session.epoch;
        selected_id = views.empty() ? 0 : views.front().id;
        new_name[0] = rename_text[0] = 0;
    }
    const auto chosen = selected();
    ImGui::TextUnformatted("Saved cameras");
    ImGui::TextWrapped("Name and save a view here. Views are saved automatically to this level and return when you revisit it.");
    if (!session.available)
        ImGui::TextWrapped("Enter Photo Mode in a loaded level to use saved cameras.");
    else
        ImGui::Text("This level: %u saved cameras", static_cast<unsigned>(views.size()));
    auto request = [&](const camera_bookmarks::View &view)
    {
        if (g_camera_bookmark_session.request_restore(view, session.epoch))
        {
            selected_id = view.id;
            rename_text[0] = 0;
            g_camera_bookmark_status.clear();
        }
        else g_camera_bookmark_status = "The camera session changed. Select the view again.";
    };
    ImGui::BeginDisabled(!session.has_camera || views.empty());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##saved_camera", chosen ? chosen->name.c_str() : "No saved cameras", ImGuiComboFlags_HeightLarge))
    {
        for (const auto &view : views)
        {
            ImGui::PushID(view.name.c_str());
            if (ImGui::Selectable(view.name.c_str(), view.id == selected_id)) request(view);
            if (view.id == selected_id) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    std::size_t index = 0;
    while (index < views.size() && views[index].id != selected_id) ++index;
    if (ImGui::Button("Previous view") && !views.empty())
        request(views[(index + views.size()-1) % views.size()]);
    ImGui::SameLine();
    if (ImGui::Button("Next view") && !views.empty())
        request(views[(index+1) % views.size()]);
    if (ImGui::Button("Restore selected view") && chosen) request(*chosen);
    ImGui::EndDisabled();
    if (session.restore_status == -1)
        ImGui::TextWrapped("This view could not be restored in the current camera state or zoom range. Your camera was kept unchanged.");

    if (session.has_camera && !session.lens_settled)
        ImGui::TextWrapped("Let zoom and roll finish settling before saving this view.");
    ImGui::BeginDisabled(!session.has_camera || !session.lens_settled || !g_camera_bookmarks.can_save());
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##new_camera_name", "New camera name (optional)", new_name, sizeof(new_name));
    if (ImGui::Button("Save camera position"))
    {
        std::string name = new_name;
        if (name.empty())
        {
            for (unsigned n=1; n<=camera_bookmarks::per_level_limit+1; ++n)
            {
                name = "Camera " + std::to_string(n);
                if (std::none_of(views.begin(), views.end(), [&](const auto &view) {
                    return camera_bookmarks::same_name(view.name, name); })) break;
            }
        }
        const auto result = g_camera_bookmarks.save_new(session.context.level_key, name, session.camera);
        if (result)
        {
            selected_id = result.id;
            new_name[0] = rename_text[0] = 0;
            g_camera_bookmark_status = "Saved " + name + ". Position, angle, zoom and roll are stored.";
        }
        else g_camera_bookmark_status = result.message;
    }
    ImGui::EndDisabled();
    if (ImGui::TreeNode("Manage selected camera"))
    {
        ImGui::BeginDisabled(!chosen || !g_camera_bookmarks.can_save());
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##rename_camera", "New name", rename_text, sizeof(rename_text));
        auto changed = [&](const camera_bookmarks::Result &result, const char *message)
        {
            g_camera_bookmark_status = result ? message : result.message;
            if (result) g_camera_bookmark_session.changed_view(result.id, g_camera_bookmarks.find(result.id));
        };
        if (ImGui::Button("Rename camera") && chosen)
            changed(g_camera_bookmarks.rename(chosen->id, rename_text), "Camera renamed.");
        ImGui::BeginDisabled(!session.has_camera || !session.lens_settled);
        if (ImGui::Button("Replace with current view") && chosen)
            changed(g_camera_bookmarks.update(chosen->id, session.camera), "Saved camera updated to your current view.");
        ImGui::EndDisabled();
        if (ImGui::Button("Delete selected camera") && chosen)
            changed(g_camera_bookmarks.remove(chosen->id), "Camera deleted. The previous file is retained as a backup.");
        ImGui::EndDisabled();
        ImGui::TreePop();
    }
    if (!g_camera_bookmark_status.empty()) ImGui::TextWrapped("%s", g_camera_bookmark_status.c_str());
    if (ImGui::TreeNode("Saved camera files"))
    {
        ImGui::TextWrapped("Stored beside the mod in UnchartedPhotoModeFix.Cameras.txt; the previous save is kept as .bak.");
        if (session.available) ImGui::TextWrapped("Level: %s", session.context.level_key.c_str());
        if (ImGui::Button("Reload saved cameras"))
        {
            const auto result = g_camera_bookmarks.load(g_camera_bookmark_path);
            g_camera_bookmark_status = result ? "Saved cameras reloaded." : result.message;
            if (result)
            {
                g_camera_bookmark_session.reloaded();
                if (session.gaze_id)
                    g_camera_bookmark_session.changed_view(session.gaze_id, g_camera_bookmarks.find(session.gaze_id));
                if(session.right_gaze_id&&session.right_gaze_id!=session.gaze_id)
                    g_camera_bookmark_session.changed_view(session.right_gaze_id,g_camera_bookmarks.find(session.right_gaze_id));
            }
        }
        ImGui::TreePop();
    }
    ImGui::Separator();
}

void draw_player_placement()
{
    const auto placement = g_player_placement.snapshot();
    const auto camera = g_camera_bookmark_session.snapshot();
    ImGui::TextUnformatted("Chloe position");
    const bool available = placement.installed && placement.available &&
        camera.available && camera.has_camera && camera.epoch == placement.epoch &&
        g_manual_camera_owned.load(std::memory_order_acquire) && game_is_foreground();
    ImGui::TextWrapped("Move or rotate her whole character around her feet, keeping the current pose.");
    if(!available)
    {
        if(!camera.available||!camera.has_camera)
            ImGui::TextWrapped("Enter Photo Mode with F6, then press H to hide the game's settings and activate the free camera.");
        else if(!placement.available)
            ImGui::TextWrapped("Pause the scene with Space to position Chloe. She must be loaded in the current scene.");
        else if(camera.epoch!=placement.epoch||!g_manual_camera_owned.load(std::memory_order_acquire))
            ImGui::TextWrapped("Waiting for the current Photo Mode camera. Hide the native settings with H if they are open.");
        else if(!game_is_foreground())ImGui::TextWrapped("Return to the game window to use the position controls.");
    }
    ImGui::BeginDisabled(!available);
    if (ImGui::Button("Move Chloe foot to camera", ImVec2(-1.0f, 0)))
    {
        AcquireSRWLockShared(&g_camera_state_lock);
        const bool camera_ready = g_camera_state.initialized;
        const Vec3 position = g_camera_state.position;
        ReleaseSRWLockShared(&g_camera_state_lock);
        if (camera_ready)
            g_player_placement.request({position.x, position.y, position.z, 0}, placement.epoch);
    }
    auto values=placement.controls;
    bool changed=false;
    const char *axes[]={"X","Y (up/down)","Z"};
    for(unsigned kind=0;kind<2;++kind)
    {
        ImGui::PushID(static_cast<int>(kind));
        ImGui::TextUnformatted(kind ? "Rotation (degrees)" : "Translation (metres)");
        auto &channels=kind ? values.rotation : values.translation;
        for(unsigned axis=0;axis<3;++axis)
        {
            ImGui::PushID(static_cast<int>(axis));
            ImGui::TextUnformatted(kind ? (axis==0?"X":axis==1?"Y":"Z") : axes[axis]);
            ImGui::SameLine();
            if(ImGui::SmallButton("Reset to 0")){channels[axis]=0;changed=true;}
            // Slider bounds are a convenient working range, not a placement
            // restriction. Typed finite values may exceed them in either direction.
            const float range=kind ? 180.0f : 10.0f;
            ImGui::SetNextItemWidth(-1.0f);
            changed=ImGui::SliderFloat("##slider",&channels[axis],std::min(-range,channels[axis]),
                std::max(range,channels[axis]),kind ? "%.1f" : "%.3f")||changed;
            ImGui::SetNextItemWidth(-1.0f);
            changed=ImGui::InputFloat("##value",&channels[axis],0,0,kind ? "%.1f" : "%.3f")||changed;
            ImGui::PopID();
        }
        ImGui::PopID();
    }
    if(changed)g_player_placement.request_controls(values,placement.epoch);
    if(ImGui::Button("Reset character position and rotation"))
        g_player_placement.request_controls({},placement.epoch,true);
    draw_chloe_reattach_button();
    ImGui::TextWrapped("Reattach refreshes her hair and necklace at the current position, keeping her pose and expression.");
    ImGui::EndDisabled();
    if(placement.available)ImGui::TextWrapped(placement.restore_on_resume ?
        "Space returns Chloe to the cutscene's original placement." :
        "Space continues gameplay from this position.");
    if(!placement.installed)ImGui::TextWrapped("Character position controls are unavailable. Details are in the ReShade log.");
    else if(!placement.available||placement.pending||placement.status!=native_player_placement::Status::idle)
        ImGui::TextWrapped("%s",native_player_placement::status_text(placement.status));
    ImGui::Separator();
}

void draw_camera_controls(reshade::api::effect_runtime *runtime)
{
    if (InterlockedCompareExchange(&g_initialization_state, 0, 0) != 1)
    {
        ImGui::TextUnformatted("Camera is inactive. Check the ReShade log for the reason.");
        return;
    }
    std::string conflict;
    for(const auto &[setting,label]:std::array<std::pair<const char *,const char *>,5>{{
        {"KeyOverlay","ReShade menu"},{"KeyScreenshot","ReShade screenshot"},{"KeyEffects","ReShade effects"},
        {"KeyNextPreset","ReShade next preset"},{"KeyPreviousPreset","ReShade previous preset"}}})
    {
        char value[128]{};std::size_t length=sizeof(value);
        if(reshade::get_config_value(runtime,"INPUT",setting,value,&length)&&std::strtol(value,nullptr,10)==g_camera_switch.settings.key)
        {if(!conflict.empty())conflict+=", ";conflict+=label;}
    }
    g_camera_switch.draw(GetTickCount64()/1000.,conflict);
    draw_camera_bookmarks();
    // The game update and overlay can run on different threads. Snapshot and
    // commit only the adjustable fields under the existing camera-state lock.
    AcquireSRWLockShared(&g_camera_state_lock);
    Configuration controls = g_configuration;
    ReleaseSRWLockShared(&g_camera_state_lock);
    ImGui::TextUnformatted("Ledge, hanging and lockpicking cameras");
    const bool outfit_changed=ImGui::Checkbox("Use original camera with non-Western clothing",&controls.original_camera_other_outfits);
    static bool outfit_save_failed=false;
    if(outfit_changed)outfit_save_failed=!save_boolean_setting(L"ActionCamera",L"OriginalCameraForOtherOutfits",controls.original_camera_other_outfits);
    ImGui::TextWrapped("On by default. Chloe in Western clothing keeps your chosen cameras either way. Turn this off to try those cameras with her non-Western clothing in Chapter 2. Framing with that outfit is unverified. Saves automatically.");
    if(outfit_save_failed)ImGui::TextWrapped("The outfit camera preference could not be saved. It still applies for this session.");
    ImGui::Separator();
    ImGui::BeginDisabled(!g_camera_recenter.ready());
    const bool recenter_changed=ImGui::Checkbox("Keep my camera angle after entering",&controls.disable_camera_recenter);
    ImGui::EndDisabled();
    static bool recenter_save_failed=false;
    if(recenter_changed)recenter_save_failed=!save_boolean_setting(L"ActionCamera",L"DisableAutomaticRecentering",controls.disable_camera_recenter);
    ImGui::TextWrapped("One toggle for all three: keeps the initial camera positioning, then stops automatic recentering. Turn it off to restore normal behaviour. Saves automatically.");
    if(recenter_save_failed)ImGui::TextWrapped("The preference could not be saved. It still applies for this session.");
    if(!g_camera_recenter.ready())ImGui::TextWrapped("Automatic recentering control is unavailable for this game build.");
    ImGui::Separator();
    ImGui::TextUnformatted("Lockpicking camera");
    ImGui::BeginDisabled(!g_action_camera.ready());
    bool lockpick_changed = ImGui::Checkbox("Low rear three-quarter view", &controls.lockpick_rear_camera);
    if (controls.lockpick_rear_camera)
        lockpick_changed = ImGui::Checkbox("Reverse camera side", &controls.lockpick_opposite_side) || lockpick_changed;
    ImGui::EndDisabled();
    static bool lockpick_save_failed = false;
    if (lockpick_changed) lockpick_save_failed = !save_lockpick_camera_controls(controls);
    bool changed = lockpick_changed || recenter_changed || outfit_changed;
    ImGui::TextWrapped("Starts low and diagonally behind her hips. Pan the camera normally from there. Choices save automatically; start another lockpick to apply them.");
    if (lockpick_save_failed)
    {
        ImGui::TextWrapped("Could not save the lockpicking camera choices. They apply for this session; retry before restarting.");
        if (ImGui::Button("Retry saving lockpicking choices")) lockpick_save_failed = !save_lockpick_camera_controls(controls);
    }
    if (!g_action_camera.ready()) ImGui::TextWrapped("Lockpicking camera unavailable. The original view is retained.");
    ImGui::Separator();
    ImGui::TextUnformatted("Ledge-hanging camera");
    ImGui::PushID("ledge_camera");
    ImGui::BeginDisabled(!g_action_camera.ready());
    bool ledge_changed = ImGui::Checkbox("Low rear three-quarter view", &controls.ledge_rear_camera);
    if (controls.ledge_rear_camera)
    {
        ledge_changed = ImGui::Checkbox("Reverse camera side", &controls.ledge_opposite_side) || ledge_changed;
        ledge_changed = ImGui::SliderInt("Up/down sensitivity", &controls.ledge_vertical_percent, 10, 100, "%d%%") || ledge_changed;
    }
    ImGui::EndDisabled();
    static bool ledge_save_failed = false;
    if (ledge_changed) ledge_save_failed = !save_ledge_camera_controls(controls);
    changed = ledge_changed || changed;
    ImGui::TextWrapped("Follows her hips through ledge grabs and climbs. Pan normally to look above the ledge. Choices save automatically; grab a ledge again to apply them. Native collision checks remain enabled.");
    if (ledge_save_failed)
    {
        ImGui::TextWrapped("Could not save ledge-camera choices. They apply for this session only.");
        if (ImGui::Button("Retry saving ledge choices")) ledge_save_failed = !save_ledge_camera_controls(controls);
    }
    if (!g_action_camera.ready()) ImGui::TextWrapped("Ledge camera unavailable. The original view is retained.");
    else if(!g_action_camera.settling_ready()) ImGui::TextWrapped("Faster downward settling is unavailable. The regular ledge camera and hip following still work.");
    ImGui::PopID();
    ImGui::Separator();
    ImGui::TextUnformatted("Aiming camera");
    ImGui::BeginDisabled(!g_aiming_hud.ready());
    bool fade_hud = g_aiming_hud.requested();
    static bool hud_save_failed = false;
    int hud_opacity = static_cast<int>(g_aiming_hud.opacity_percent());
    bool hud_changed = ImGui::Checkbox("Fade weapon HUD while aiming", &fade_hud);
    if (fade_hud)
        hud_changed = ImGui::SliderInt("Weapon HUD opacity", &hud_opacity, 0, 100, "%d%%") || hud_changed;
    auto save_hud = [&]() {
        const auto *path = configuration_path();
        wchar_t text[16]{};
        if (!path) return false;
        swprintf_s(text,16,L"%d",hud_opacity);
        const bool choice = save_boolean_setting(L"AimingCamera",L"FadeWeaponHud",fade_hud);
        return WritePrivateProfileStringW(L"AimingCamera",L"HudOpacityPercent",text,path)!=FALSE && choice;
    };
    if (hud_changed)
    {
        g_aiming_hud.request(fade_hud);
        g_aiming_hud.request_opacity(static_cast<unsigned>(hud_opacity));
        hud_save_failed = !save_hud();
    }
    ImGui::EndDisabled();
    if (hud_save_failed)
    {
        ImGui::TextWrapped("Could not save the weapon HUD choice. It applies for this session only.");
        if (ImGui::Button("Retry saving HUD choice")) hud_save_failed = !save_hud();
    }
    if (!g_aiming_hud.ready()) ImGui::TextWrapped("Weapon HUD fading is unavailable. Original opacity is retained.");
    ImGui::BeginDisabled(!g_action_camera.ready());
    bool aiming_changed = ImGui::Checkbox("Wider rear view while aiming", &controls.aiming_reference_camera);
    aiming_changed = ImGui::Checkbox("Reduce aiming camera bob", &controls.reduce_aiming_bob) || aiming_changed;
    ImGui::EndDisabled();
    static bool aiming_save_failed = false;
    if (aiming_changed) aiming_save_failed = !save_aiming_camera_controls(controls);
    changed = aiming_changed || changed;
    ImGui::TextWrapped("Uses your reference framing for standing pistol and rifle aim. Normal aiming, recoil and the centered crosshair remain active. Saves automatically; release aim and aim again to apply.");
    ImGui::TextWrapped("Reduce aiming camera bob turns off the added sway during standing pistol and rifle aim, including walking. It works with either camera framing.");
    if (aiming_save_failed)
    {
        ImGui::TextWrapped("Could not save the aiming-camera choice. It applies for this session only.");
        if (ImGui::Button("Retry saving aiming choice")) aiming_save_failed = !save_aiming_camera_controls(controls);
    }
    if (!g_action_camera.ready()) ImGui::TextWrapped("Aiming camera unavailable. The original view is retained.");
    ImGui::Separator();
    ImGui::TextUnformatted("Interaction cameras");
    ImGui::BeginDisabled(!g_action_camera.interactions_ready());
    bool interaction_changed = ImGui::Checkbox("Low rear view while writing on the map",&controls.map_rear_camera);
    interaction_changed = ImGui::Checkbox("Low rear view when Chloe takes a photo",&controls.phone_rear_camera) || interaction_changed;
    interaction_changed = ImGui::Checkbox("Low rear view when using shrine levers",&controls.lever_rear_camera) || interaction_changed;
    if(controls.lever_rear_camera)
        interaction_changed = ImGui::Combo("Indoor lever framing",&controls.lever_camera_side,
            "Follow the game's side\0Chloe on the left\0Chloe on the right\0") || interaction_changed;
    ImGui::EndDisabled();
    changed = interaction_changed || changed;
    static bool interaction_save_failed = false;
    if(interaction_changed)interaction_save_failed = !save_interaction_camera_controls(controls);
    ImGui::TextWrapped("Frames her hips during the interaction, then smoothly returns to the normal view. Pan normally. Camera collision stays active. Side changes apply to the next interaction; choices save automatically.");
    if(!g_action_camera.interactions_ready())ImGui::TextWrapped("Interaction cameras are unavailable for this game build. The original view is retained.");
    else if(!g_action_camera.animated_interactions_ready())ImGui::TextWrapped("The outdoor cinematic lever camera is unavailable. Indoor levers and the other camera options still work.");
    if(interaction_save_failed)
    {
        ImGui::TextWrapped("Could not save interaction-camera choices. They apply for this session only.");
        if(ImGui::Button("Retry saving interaction choices"))interaction_save_failed = !save_interaction_camera_controls(controls);
    }
    ImGui::Separator();
    ImGui::TextUnformatted("Movement controls apply immediately. Save to keep them for the next launch.");
    ImGui::TextUnformatted("F6: Photo Mode | H: show/hide menu | RMB: look | Shift: boost");
    ImGui::TextUnformatted("Space: play/pause the scene while Photo Mode stays open.");
    const auto taa_status = g_native_taa.status();
    ImGui::TextUnformatted(taa_status == native_taa::Status::native_off ? "F7: native TAA off" :
        taa_status == native_taa::Status::native_on ? "F7: native TAA on" :
        taa_status == native_taa::Status::reconstruction_bypass ? "F7: native TAA bypassed by DLSS/DLAA or FSR" :
        taa_status == native_taa::Status::outside_photo ? "F7: enter Photo Mode to toggle native TAA" :
        "Native TAA toggle unavailable for this build.");
    const int playback_status = g_photo_playback.status();
    ImGui::TextUnformatted(playback_status == 2 ? "Scene: playback enabled (other game pauses still apply)." :
        playback_status == 1 ? "Scene: paused." : playback_status == -1 ?
        "Playback unavailable in this session. Exit and re-enter Photo Mode." : "Scene playback: enter Photo Mode first.");
    cinematic_rewind_ui::draw(g_cinematic_rewind.snapshot());
    ImGui::TextUnformatted("Expressions: F6 > H > scroll to the bottom > Facial Expression");
    ImGui::TextUnformatted(raw_mouse::has_received_motion()
        ? "Mouse input: raw motion received."
        : "Mouse input: waiting for raw motion from the game window.");
    ImGui::TextUnformatted("Move speed");
    ImGui::SetNextItemWidth(-1.0f);
    changed = ImGui::SliderFloat("##move_speed", &controls.movement_speed, 0.1f, 10.0f, "%.2f") || changed;
    float vertical_percent = controls.vertical_speed_multiplier * 100.0f;
    ImGui::TextUnformatted("Vertical speed (%)");
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##vertical_speed", &vertical_percent, 1.0f, 100.0f, "%.0f"))
    {
        controls.vertical_speed_multiplier = vertical_percent / 100.0f;
        changed = true;
    }
    float mouse_percent = controls.mouse_sensitivity / 0.0005f * 100.0f;
    ImGui::TextUnformatted("Mouse look speed (%)");
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##mouse_speed", &mouse_percent, 10.0f, 500.0f, "%.0f"))
    {
        controls.mouse_sensitivity = mouse_percent / 100.0f * 0.0005f;
        changed = true;
    }
    ImGui::TextUnformatted("Shift boost");
    ImGui::SetNextItemWidth(-1.0f);
    changed = ImGui::SliderFloat("##shift_boost", &controls.boost_multiplier, 1.0f, 10.0f, "%.1fx") || changed;
    changed = ImGui::Checkbox("Reverse Q/E direction", &controls.invert_vertical_keys) || changed;
    ImGui::TextUnformatted(controls.invert_vertical_keys ? "Q: camera up | E: camera down" : "Q: camera down | E: camera up");
    if (changed)
    {
        AcquireSRWLockExclusive(&g_camera_state_lock);
        g_configuration.movement_speed = controls.movement_speed;
        g_configuration.vertical_speed_multiplier = controls.vertical_speed_multiplier;
        g_configuration.mouse_sensitivity = controls.mouse_sensitivity;
        g_configuration.boost_multiplier = controls.boost_multiplier;
        g_configuration.invert_vertical_keys = controls.invert_vertical_keys;
        g_configuration.lockpick_rear_camera = controls.lockpick_rear_camera;
        g_configuration.disable_camera_recenter = controls.disable_camera_recenter;
        g_configuration.original_camera_other_outfits = controls.original_camera_other_outfits;
        g_configuration.lockpick_opposite_side = controls.lockpick_opposite_side;
        g_configuration.ledge_rear_camera = controls.ledge_rear_camera;
        g_configuration.ledge_opposite_side = controls.ledge_opposite_side;
        g_configuration.ledge_vertical_percent = controls.ledge_vertical_percent;
        g_configuration.aiming_reference_camera = controls.aiming_reference_camera;
        g_configuration.reduce_aiming_bob = controls.reduce_aiming_bob;
        g_configuration.lever_rear_camera = controls.lever_rear_camera;
        g_configuration.map_rear_camera = controls.map_rear_camera;
        g_configuration.phone_rear_camera = controls.phone_rear_camera;
        g_configuration.lever_camera_side = controls.lever_camera_side;
        ReleaseSRWLockExclusive(&g_camera_state_lock);
        g_action_camera.request(controls.lockpick_rear_camera, controls.lockpick_opposite_side);
        g_camera_recenter.request(controls.disable_camera_recenter);
        g_camera_recenter.request_outfit_gate(controls.original_camera_other_outfits);
        g_action_camera.request_outfit_gate(controls.original_camera_other_outfits);
        g_action_camera.request_ledge(controls.ledge_rear_camera, controls.ledge_opposite_side, controls.ledge_vertical_percent);
        g_action_camera.request_aim(controls.aiming_reference_camera);
        g_action_camera.request_aim_bob(controls.reduce_aiming_bob);
        g_action_camera.request_interactions(controls.lever_rear_camera,controls.lever_camera_side,controls.map_rear_camera,controls.phone_rear_camera);
    }
    static int save_status = 0;
    if (changed) save_status = 0;
    if (ImGui::Button("Save camera controls"))
    {
        save_status = save_camera_controls(controls) ? 1 : -1;
        if (save_status > 0) { lockpick_save_failed = false; ledge_save_failed = false; aiming_save_failed = false; interaction_save_failed = false; }
    }
    if (save_status > 0) ImGui::TextUnformatted("Saved to UnchartedPhotoModeFix.ini.");
    if (save_status < 0) ImGui::TextUnformatted("Some settings could not be saved. Check INI write access before restarting.");
}

void draw_sun_controls()
{
    const auto sun=g_native_sun.snapshot();
    ImGui::TextWrapped("Rotate the scene's sunlight while Photo Mode remains active. Reset restores the level's original direction.");
    ImGui::BeginDisabled(!sun.available);
    float yaw=sun.yaw_degrees,pitch=sun.pitch_degrees;
    ImGui::TextUnformatted("Sun rotation");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##sun_rotation",&yaw,sun.minimum_yaw,sun.maximum_yaw,"%.1f degrees"))
        g_native_sun.request_yaw(yaw,sun.epoch);
    ImGui::TextUnformatted("Sun height");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##sun_height",&pitch,sun.minimum_pitch,sun.maximum_pitch,"%.1f degrees"))
        g_native_sun.request_pitch(pitch,sun.epoch);
    if (ImGui::Button("Reset sunlight"))g_native_sun.request_reset(sun.epoch);
    ImGui::EndDisabled();
    if (!sun.available)ImGui::TextWrapped("Sun controls become available in a supported Photo Mode scene.");
    if (sun.status==native_sun::Status::write_blocked)
        ImGui::TextWrapped("The scene changed before the sunlight adjustment could be applied.");
}

void draw_cutscene_photo_key_controls()
{
    bool enabled=g_cutscene_photo_key.requested();
    ImGui::BeginDisabled(!g_cutscene_photo_key.ready());
    bool changed=ImGui::Checkbox("Space opens Photo Mode in cutscenes",&enabled);
    ImGui::EndDisabled();
    static bool save_failed=false;
    if(changed)g_cutscene_photo_key.request(enabled);
    bool hidden_pause=g_cutscene_photo_key.pause_requested();
    ImGui::BeginDisabled(!g_cutscene_photo_key.ready());
    if(ImGui::Checkbox("Space pauses cutscenes with menus hidden",&hidden_pause))
    {
        g_cutscene_photo_key.select(hidden_pause?native_cutscene_photo_key::Runtime::Action::hidden_pause:
            native_cutscene_photo_key::Runtime::Action::disabled);
        changed=true;
    }
    ImGui::EndDisabled();
    if(changed)
    {
        const auto *path = configuration_path();
        const auto action=g_cutscene_photo_key.action();
        const wchar_t *value=action==native_cutscene_photo_key::Runtime::Action::photo_mode?L"1":
            action==native_cutscene_photo_key::Runtime::Action::hidden_pause?L"2":L"0";
        const bool saved=path&&WritePrivateProfileStringW(L"PhotoMode",L"CutsceneSpaceAction",value,path);
        const bool legacy_saved=save_boolean_setting(L"PhotoMode",L"SpaceOpensPhotoModeInCutscenes",g_cutscene_photo_key.requested());
        save_failed=!saved||!legacy_saved;
    }
    ImGui::TextWrapped("Choose one Space action; enabling either turns the other off and saves your choice. Hidden pause uses Photo Mode with menus closed. Move the camera if you like; H shows game options and Home opens this panel. Press Space again with this panel closed to return to the cutscene camera and resume. F6 still opens normal Photo Mode.");
    if(g_cutscene_photo_key.owns_hidden_session())ImGui::TextUnformatted("Cutscene paused. Close this panel, then press Space to return and resume.");
    if(!g_cutscene_photo_key.ready())ImGui::TextWrapped("The cutscene shortcut is unavailable for this game build.");
    if(save_failed)ImGui::TextWrapped("The preference could not be saved. It still applies for this session.");
    ImGui::Separator();
}

void draw_menu_photo_controls()
{
    using MenuStatus=native_cutscene_photo_key::Runtime::MenuStatus;
    bool active=g_cutscene_photo_key.photo_active();
    ImGui::BeginDisabled(!g_cutscene_photo_key.ready()||g_cutscene_photo_key.menu_status()==MenuStatus::pending);
    if(ImGui::Checkbox("Photo Mode (hide game UI)",&active))
        g_cutscene_photo_key.request_from_menu(active,raw_mouse::focus_generation(),GetTickCount64());
    ImGui::EndDisabled();
    if(g_cutscene_photo_key.menu_status()==MenuStatus::unavailable)
        ImGui::TextWrapped("Photo Mode could not change here. Try again when the game allows it.");
    bool controls=g_camera_with_overlay.load(std::memory_order_relaxed);
    static bool save_failed=false;
    if(ImGui::Checkbox("Allow camera controls with ReShade open",&controls))
    {
        g_camera_with_overlay.store(controls,std::memory_order_release);
        g_overlay_camera_input.publish({});
        save_failed=!save_boolean_setting(L"FreeCamera",L"AllowControlsWithReShade",controls);
    }
    if(ImGui::IsItemHovered())ImGui::SetTooltip("Move the pointer outside panels to use the usual camera controls. Typing and dragging controls keep priority. H still shows or hides the game UI.");
    if(save_failed)ImGui::TextWrapped("The preference could not be saved. It still applies for this session.");
    ImGui::Separator();
}

void draw_ultrawide_controls()
{
    const auto status=g_native_ultrawide.status();
    bool enabled=g_native_ultrawide.requested();
    ImGui::BeginDisabled(status!=native_ultrawide::Runtime::Status::ready);
    const bool changed=ImGui::Checkbox("Ultrawide fix (cutscenes and gameplay)",&enabled);
    ImGui::EndDisabled();
    static bool save_failed=false;
    if(changed)
    {
        g_native_ultrawide.request(enabled);
        save_failed=!save_boolean_setting(L"Ultrawide",L"Enabled",enabled);
        if(enabled)
        {
            g_native_photo_frames.set(true);
            const bool frame_saved=save_boolean_setting(L"PhotoMode",L"FitFramesToUltrawide",true);
            save_failed=save_failed||!frame_saved;
        }
    }
    ImGui::TextWrapped("Applies immediately at 3440 x 1440 or 2560 x 1080, including during cutscenes. Saves across restarts and enables ultrawide photo frames.");
    if(status==native_ultrawide::Runtime::Status::conflicting_mod)
        ImGui::TextWrapped("Another ultrawide mod is loaded. Close the game and remove that fix before using this one.");
    else if(status!=native_ultrawide::Runtime::Status::ready)
        ImGui::TextWrapped("The ultrawide fix is unavailable for this game build.");
    else if(enabled)
    {
        const auto size=g_native_ultrawide.dimensions();
        if(ultrawide::supported(size))ImGui::Text("Active: %u x %u",size.width,size.height);
        else ImGui::TextWrapped("Waiting for a supported game resolution. Other resolutions keep the game's normal behavior.");
    }
    if(save_failed)ImGui::TextWrapped("The preference could not be saved. It still applies for this session.");
    ImGui::Separator();
}

void draw_photo_studio(reshade::api::effect_runtime *runtime)
{
    if (InterlockedCompareExchange(&g_initialization_state, 0, 0) == executable_check_failed)
    {
        ImGui::TextWrapped("%s", supported_game::current_message().c_str());
        return;
    }
    if(g_game_target.load(std::memory_order_acquire)==supported_game::Target::uncharted4)
    {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted("UNCHARTED 4 - Photo Studio image-quality compatibility");
        ImGui::TextUnformatted("Home: close this panel");
        draw_ultrawide_controls();
        draw_image_quality_controls(runtime);
        ImGui::PopTextWrapPos();
        return;
    }
    // ReShade owns this resizable tab. Flow with its available width and font
    // size; fixed pixel columns caused the older overlay to clip at 150% text.
    g_pose_editor_panel.observe_panel();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted("F6: enter Photo Mode | Home: close this panel");
    ImGui::TextUnformatted("Space: play / pause | H: native photo settings and expressions");
    ImGui::TextUnformatted("Drag the title bar to move. Hold Shift to dock; drag a corner to resize.");
    const bool thumbnail_busy=g_native_face_panel.pending()||g_pose_editor_panel.thumbnail_pending();
    if(thumbnail_busy)ImGui::TextUnformatted("Saving thumbnail... Your camera will return automatically.");
    ImGui::BeginDisabled(thumbnail_busy);
    draw_menu_photo_controls();
    draw_ultrawide_controls();
    draw_cutscene_photo_key_controls();
    g_sections_menu.draw(g_sections);
    save_section_order_if_changed();
    if(g_section_order_save_failed)ImGui::TextWrapped("Section order changed for this session, but could not be saved.");
    photo_studio_sections::draw_tabs(g_sections,[&](photo_studio_sections::Section section)
    {
        using photo_studio_sections::Section;
        switch(section)
        {
        case Section::poses:
            draw_body_pose_controls(runtime);
            draw_eye_gaze_controls();
            break;
        case Section::camera: draw_camera_controls(runtime);break;
        case Section::position: draw_player_placement();break;
        case Section::pose_editor:
            if(ImGui::CollapsingHeader("Hand poses",ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::PushID("hand_poses");
                g_hand_pose_panel.draw(g_body_pose);
                ImGui::PopID();
            }
            ImGui::Separator();
            g_pose_editor_panel.draw_controls(g_body_pose);
            break;
        case Section::expressions: draw_expression_controls(runtime);break;
        case Section::accessories:
        {
            bool alternate=g_chloe_model_detail.alternate();
            static bool appearance_save_failed=false;
            ImGui::BeginDisabled(!g_chloe_model_detail.ready());
            if (ImGui::Checkbox("Nude Chloe",&alternate))
            {
                g_chloe_model_detail.select_alternate(alternate);
                appearance_save_failed=!save_boolean_setting(L"Character",L"Genesis9Appearance",alternate);
            }
            if (alternate)
            {
                bool shoes=g_chloe_model_detail.shoes();
                ImGui::Indent();
                ImGui::BeginDisabled(!g_chloe_model_detail.has_shoes());
                if (ImGui::Checkbox("Keep shoes on",&shoes))
                {
                    g_chloe_model_detail.set_shoes(shoes);
                    appearance_save_failed=!save_boolean_setting(L"Character",L"KeepShoesOn",shoes);
                }
                ImGui::EndDisabled();
                ImGui::Unindent();
            }
            ImGui::EndDisabled();
            if (!g_chloe_model_detail.ready())
                ImGui::TextWrapped("%s",g_chloe_model_detail.error());
            else if (!g_chloe_model_detail.has_paired_geometry())
                ImGui::TextWrapped("Your appearance selection will apply when Chloe's model loads.");
            if (appearance_save_failed) ImGui::TextWrapped("Appearance changed for this session. Saving the setting failed.");
            bool enabled=g_body_pose.motion_enabled();
            static bool save_failed=false;
            ImGui::BeginDisabled(!g_eye_gaze.installed());
            if (ImGui::Checkbox("Breast and glute physics",&enabled))
            {
                g_body_pose.set_motion_enabled(enabled);
                save_failed=!save_boolean_setting(L"Character",L"UHSBodyPhysics",enabled);
            }
            ImGui::BeginDisabled(!enabled);
            int intensity=g_body_pose.motion_intensity();
            if (ImGui::SliderInt("Physics intensity",&intensity,0,200,"%d%%",ImGuiSliderFlags_AlwaysClamp))
                g_body_pose.set_motion_intensity(intensity);
            static bool intensity_save_failed=false;
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                const auto *path=configuration_path();
                intensity_save_failed=!path || !WritePrivateProfileStringW(L"Character",L"PhysicsIntensityPercent",
                    std::to_wstring(g_body_pose.motion_intensity()).c_str(),path);
            }
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            if (save_failed || intensity_save_failed) ImGui::TextWrapped("Physics changed for this session. Saving the setting failed.");
            ImGui::Separator();
            g_accessory_panel.draw(g_cloth_pose.accessories());
            break;
        }
        case Section::image_quality: draw_image_quality_controls(runtime);break;
        case Section::photo_mode:
            photo_options_ui::draw(g_native_photo_options,g_native_photo_frames,
                [](bool value){return save_boolean_setting(L"PhotoMode",L"FitFramesToUltrawide",value);},g_native_ultrawide.requested());
            if(ImGui::CollapsingHeader("Sunlight"))draw_sun_controls();
            ImGui::TextWrapped("Use Position to move Chloe, Camera for saved views, and Expressions for her face.");
            break;
        }
    });
    ImGui::EndDisabled();
    ImGui::PopTextWrapPos();
}

void draw_pose_viewport(reshade::api::effect_runtime *runtime)
{
    if(g_game_target.load(std::memory_order_acquire)==supported_game::Target::uncharted4)return;
    performance_capture::Scope timing(performance_capture::Site::pose_overlay);
    if (InterlockedCompareExchange(&g_initialization_state, 0, 0) != 1)return;
    if (runtime->get_hwnd()==g_thumbnail_window.load(std::memory_order_acquire))
    {
        thumbnail_capture::Host host{g_thumbnail_camera,g_camera_bookmark_session,g_native_photo_projection,g_cloth_pose.accessories()};
        g_native_face_panel.capture_thumbnail(*runtime,g_thumbnail_color.load(std::memory_order_acquire),
            g_expressions,g_eye_gaze,host,g_body_pose.snapshot().epoch);
        if(!g_native_face_panel.pending())g_pose_editor_panel.capture_thumbnail(host,*runtime,
            g_thumbnail_color.load(std::memory_order_acquire),g_body_pose,g_pose_previews);
    }
    if(g_native_face_panel.pending()||g_pose_editor_panel.thumbnail_pending())
    {g_overlay_camera_input.publish({});runtime->block_input_next_frame();return;}
    const bool tongue_input=g_tongue_panel.draw(g_expressions,game_is_foreground(),raw_mouse::focus_generation(),*runtime);
    const bool pose_input=g_pose_editor_panel.draw_handles(g_body_pose,g_cloth_pose,g_native_photo_projection,game_is_foreground(),
        g_reshade_overlay_open.load(std::memory_order_relaxed),raw_mouse::focus_generation(),*runtime,g_tongue_panel.owns_undo());
    if(g_camera_with_overlay.load(std::memory_order_relaxed)&&g_reshade_overlay_open.load(std::memory_order_relaxed))
    {
        pose_editor_camera::Input input;
        input.owned=true;input.epoch=g_body_pose.snapshot().epoch;
        input.focus=raw_mouse::focus_generation();input.time_ms=GetTickCount64();
        input.allowed=pose_editor_camera::viewport_available(game_is_foreground(),
            ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow),ImGui::IsAnyItemActive(),ImGui::GetIO().WantTextInput,
            g_pose_editor_panel.pointer_owned()||g_tongue_panel.pointer_owned());
        pose_editor_camera::sample_controls(input,*runtime,true,false,g_configuration.require_right_mouse_button);
        g_overlay_camera_input.publish(input);
    }
    if (tongue_input||pose_input)
        runtime->block_input_next_frame();
}

void observe_thumbnail_display(reshade::api::command_queue *,reshade::api::swapchain *swapchain,
    const reshade::api::rect *,const reshade::api::rect *,std::uint32_t,const reshade::api::rect *)
{
    if (swapchain->get_hwnd()==g_thumbnail_window.load(std::memory_order_acquire))
    {
        const auto color=swapchain->get_color_space();
        g_thumbnail_color.store(color,std::memory_order_release);
        pose_preview::display_color.store(color,std::memory_order_release);
    }
}

void on_init_device(reshade::api::device *device)
{
    if(!device || supported_game::current()==supported_game::Target::unsupported)return;
    std::uint32_t vendor=0;
    if(!device->get_property(reshade::api::device_properties::vendor_id,&vendor))return;
    if(upscaler_policy::detect(vendor)==upscaler_policy::Selection::automatic)return;
    configure_upscaler_runtime();
    g_upscaler.observe_device(vendor);
}

void on_reshade_present(reshade::api::effect_runtime *runtime)
{
    shadow_telemetry::ChloeShadowTelemetry.flags.store(
        (g_shadow_resolution.ready()?1u:0u)|(g_shadow_resolution.requested()?2u:0u)|
        (g_shadow_resolution.character_requested()?4u:0u)|
        (shadow_cascade_blend::live_resolve.load()?8u:0u)|(shadow_cascade_blend::live_prepass.load()?16u:0u)|
        (native_shadow_range::installed?32u:0u)|64u,std::memory_order_relaxed);
    shadow_telemetry::ChloeShadowTelemetry.cascade_bindings.store(shadow_cascade_blend::bindings.load(),std::memory_order_relaxed);
    shadow_telemetry::ChloeShadowTelemetry.cascade_failures.store(shadow_cascade_blend::failures.load(),std::memory_order_relaxed);

    g_aiming_hud.observe_motion(g_body_pose.motion_enabled());
    g_body_pose.next_motion_frame(g_aiming_hud.motion_aiming());
    g_sections.next_frame();
    save_section_order_if_changed();
    LONG state = InterlockedCompareExchange(&g_initialization_state, 0, 0);
    if (state == 0)
    {
        if (InterlockedCompareExchange(&g_initialization_state, 2, 0) != 0)
            return;
        load_configuration();
        g_game_base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        const auto game_target=supported_game::current();
        if (game_target==supported_game::Target::unsupported)
        {
            const auto level = supported_game::current_inspection().check == supported_game::Check::wrong_name ?
                reshade::log::level::info : reshade::log::level::error;
            reshade::log::message(level, supported_game::current_message().c_str());
            InterlockedExchange(&g_initialization_state, supported_game::current_inspection().check ==
                supported_game::Check::wrong_name ? -1 : executable_check_failed);
            return;
        }
        g_game_target.store(game_target,std::memory_order_release);
        ImageView quality_image;
        const bool image_available = create_image_view(GetModuleHandleW(nullptr), quality_image);
        if(game_target==supported_game::Target::uncharted4)
        {
            if(!image_available)
            {
                reshade::log::message(reshade::log::level::error,
                    "Uncharted Photo Studio: U4 image layout was unavailable; no hooks installed.");
                InterlockedExchange(&g_initialization_state,-1);return;
            }
            if(!g_native_ultrawide.install(g_game_base,true,game_target))
                reshade::log::message(reshade::log::level::error,
                    "Uncharted Photo Studio: U4 ultrawide signatures did not validate.");
            if(!g_shadow_resolution.install(g_game_base,true,game_target))
                reshade::log::message(reshade::log::level::error,
                    "Uncharted Photo Studio: U4 shadow signatures did not validate.");
            if(!native_shadow_range::install(g_game_base,g_shadow_resolution.ready()))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: U4 cascade range guard failed; native distances retained.");
            if(!g_dlaa.install(g_game_base,quality_image.size,g_configuration.dlaa,dlaa_runtime::uncharted4_layout))
                reshade::log::message(reshade::log::level::error,g_dlaa.error());
            else
                reshade::log::message(reshade::log::level::info,
                    "Uncharted Photo Studio: U4 native AA controls ready; NVIDIA preset K / FSR Native AA policy active.");
            reshade::log::message(reshade::log::level::info,
                "Uncharted Photo Studio: U4 compatibility mode ready (image quality and ultrawide only).");
            performance_capture::arm();
            InterlockedExchange(&g_initialization_state,1);return;
        }
        // Appearance owns its own renderer adapter and remains available if
        // optional camera settings or camera instrumentation cannot initialize.
        if (image_available)
        {
            if (!g_chloe_model_detail.install(g_game_base, quality_image.size))
                reshade::log::message(reshade::log::level::error, g_chloe_model_detail.error());
            else
                reshade::log::message(reshade::log::level::info,
                    "Uncharted Photo Studio: Chloe-only high-detail frame adapter ready; original assets and rig retained.");
        }
        if (!resolve_patch_targets())
        {
            reshade::log::message(reshade::log::level::error,
                "Uncharted Free Camera: named settings did not validate; no memory was changed.");
            InterlockedExchange(&g_initialization_state, -1);
            return;
        }
        if (image_available && g_configuration.enable_free_camera)
        {
            if (!g_native_photo_camera.initialize(g_game_base, quality_image.size, true))
                g_camera_bookmark_status = "Saved camera support did not validate for this game build.";
            if (!g_native_photo_projection.initialize(g_game_base,quality_image.size,true))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: pose marker projection did not validate.");
            if (!g_native_sun.initialize(g_game_base,quality_image.size,true))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: native sunlight controls did not validate.");
            if(!g_native_photo_options.initialize(g_game_base,quality_image.size,true))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: native Photo Mode options did not validate.");
            else if(!g_native_photo_options.install_visibility())
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: NPC-only visibility unavailable; native visibility categories remain available.");
            if(!g_native_photo_dof.install(g_game_base))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: Photo Mode DOF correction did not validate.");
            if(!g_native_photo_frames.install(g_game_base,true))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: ultrawide frame fitting did not validate.");
            if(!g_native_ultrawide.install(g_game_base,true,game_target))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: independent ultrawide fix unavailable; check compatibility or another loaded ultrawide mod.");
            if(!g_shadow_resolution.install(g_game_base,true,game_target))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: sunlight shadow resolution control did not validate.");
            if(!g_cutscene_photo_key.install(g_game_base,true))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: cutscene Space shortcut did not validate; normal Photo Mode controls retained.");
            if(!g_camera_recenter.install(g_game_base,true))
                reshade::log::message(reshade::log::level::error,"Uncharted Photo Studio: action camera recentering control did not validate.");
            g_camera_recenter.request(g_configuration.disable_camera_recenter);
            g_camera_recenter.request_outfit_gate(g_configuration.original_camera_other_outfits);
            const auto &directory = addon_directory();
            if (!directory.empty())
            {
                diagnostic_history::recorder.configure(directory/L"UnchartedPhotoModeFix.History",
                    [](const char *message){reshade::log::message(reshade::log::level::error,message);});
                diagnostic_history::recorder.drain();
                g_pose_previews.set_directory(directory/L"UnchartedPhotoModeFix.PosePreviews");
                g_pose_previews.set_expression_directory(directory/L"UnchartedPhotoModeFix.ExpressionPreviews");
                g_camera_bookmark_path = directory / L"UnchartedPhotoModeFix.Cameras.txt";
                const auto result = g_camera_bookmarks.load(g_camera_bookmark_path);
                if (!result) g_camera_bookmark_status = result.message;
                g_pose_editor_panel.initialize(directory/L"UnchartedPhotoModeFix.Poses.txt",
                    body_pose::library::entries,std::size(body_pose::library::entries),pose_editor::rig::source_ids);
                g_native_face_panel.initialize(directory/L"UnchartedPhotoModeFix.Expressions.txt");
                g_tongue_panel.initialize(directory/L"UnchartedPhotoModeFix.TonguePresets");

            }
        }
        const bool manual_camera_ready = g_configuration.enable_free_camera && image_available &&
            install_camera_hooks(quality_image.size,true);
        g_manual_camera_ready.store(manual_camera_ready,std::memory_order_release);
        if (g_configuration.enable_free_camera && !manual_camera_ready)
            reshade::log::message(reshade::log::level::error,
                "Uncharted Free Camera: camera initialization failed. Independent Photo Studio controls continue.");
        if (manual_camera_ready && !raw_mouse::attach(static_cast<HWND>(runtime->get_hwnd())))
            reshade::log::message(reshade::log::level::error,
                "Uncharted Free Camera: raw mouse listener failed; mouse look is unavailable.");
        if (image_available)
        {
            if (!g_aiming_hud.install(g_game_base, quality_image.size))
                reshade::log::message(reshade::log::level::error, g_aiming_hud.error());
            else
                reshade::log::message(reshade::log::level::info,
                    "Uncharted Photo Studio: aiming weapon HUD opacity adapter ready; crosshair unchanged.");
            g_action_camera.request(g_configuration.lockpick_rear_camera, g_configuration.lockpick_opposite_side);
            g_action_camera.request_outfit_gate(g_configuration.original_camera_other_outfits);
            g_action_camera.request_ledge(g_configuration.ledge_rear_camera, g_configuration.ledge_opposite_side, g_configuration.ledge_vertical_percent);
            g_action_camera.request_aim(g_configuration.aiming_reference_camera);
            g_action_camera.request_aim_bob(g_configuration.reduce_aiming_bob);
            g_action_camera.request_interactions(g_configuration.lever_rear_camera,g_configuration.lever_camera_side,g_configuration.map_rear_camera,g_configuration.phone_rear_camera);
            if (!g_action_camera.install(g_game_base, quality_image.size))
                reshade::log::message(reshade::log::level::error, g_action_camera.error());
            else if(!g_action_camera.settling_ready())
                reshade::log::message(reshade::log::level::warning, g_action_camera.settling_error());
            else
                reshade::log::message(reshade::log::level::info,
                    "Uncharted Photo Studio: native lockpicking and ledge camera profiles ready; collision handling retained.");
            g_photo_folder.set_window(static_cast<HWND>(runtime->get_hwnd()));
            if (!g_photo_folder.install(g_game_base, quality_image.size))
                reshade::log::message(reshade::log::level::error, g_photo_folder.error());
            if (g_configuration.enable_free_camera)
            {
                // Custom animation commands must never exist without a guard
                // covering normal and forced native Photo exits. Both exit and
                // Space callbacks finish the same release barrier before thaw.
                if (!g_photo_exit_guard.install(g_game_base, quality_image.size, &release_before_photo_exit,
                                                &prepare_photo_exit,&after_photo_exit,&commit_photo_exit))
                    reshade::log::message(reshade::log::level::error, g_photo_exit_guard.error());
                else
                {
                    // Publish this binding only after both native Photo exits
                    // have the same release barrier as Space playback.
                    const bool native_expressions_ready=g_native_expressions.initialize(g_game_base,
                        quality_image.size,true,&release_custom_expression_before_native_choice);
                    g_native_expressions_ready.store(native_expressions_ready,std::memory_order_release);
                    reshade::log::message(native_expressions_ready?reshade::log::level::info:reshade::log::level::error,
                        native_expressions_ready?"Uncharted Photo Studio: original game expression selector ready.":
                            "Uncharted Photo Studio: original game expression selector guards did not validate.");
                    g_body_pose.set_eye_gaze(&g_eye_gaze);
                    g_body_pose.set_expressions(&g_expressions);
                    g_body_pose.set_editor_sources(pose_editor::rig::source_ids.data(), pose_editor::rig::source_ids.size());
                    const bool cloth_ready = g_cloth_pose.initialize(g_game_base);
                    if (cloth_ready) g_body_pose.set_cloth_pose(&g_cloth_pose);
                    if (!g_body_pose.install(g_game_base, quality_image.size, body_pose::library::entries,
                                            std::size(body_pose::library::entries)))
                        reshade::log::message(reshade::log::level::error, g_body_pose.error());
                    else
                    {
                        if (!g_player_placement.install(g_game_base, quality_image.size, &g_cloth_pose))
                            reshade::log::message(reshade::log::level::error, g_player_placement.error());
                        else
                            reshade::log::message(reshade::log::level::info,
                                "Uncharted Photo Studio: guarded frozen player placement hooks ready.");
                        const bool physics_ready = cloth_ready && g_cloth_pose.install_physics(g_game_base, quality_image.size);
                        const bool accessory_ready=physics_ready&&g_cloth_pose.accessories().installed();
                        reshade::log::message(accessory_ready?reshade::log::level::info:reshade::log::level::error,
                            accessory_ready?"Uncharted Photo Studio: independent hair and necklace shape-lock hooks ready.":
                                "Uncharted Photo Studio: accessory frame guard failed; shape locks are unavailable.");
                        const auto attachment_invoker = physics_ready ? &cloth_pose::Runtime::invoke_hierarchy : nullptr;
                        g_body_pose.configure_retained_scale(attachment_invoker);
                        const bool expressions_ready = g_expressions.configure(g_game_base, quality_image.size,
                            expression_pose::library::entries, std::size(expression_pose::library::entries),
                            &body_pose::Runtime::current_face_owner, &body_pose::Runtime::invoke_retained_scale,
                            &body_pose::Runtime::current_face_owner_diagnostic);
                        if (!physics_ready)
                            reshade::log::message(reshade::log::level::error,
                                "Uncharted Photo Studio: native cloth guards did not validate; attachment adjustment is unavailable.");
                        if (!g_eye_gaze.install(g_game_base, quality_image.size,
                            cloth_ready ? &observe_character_hierarchy : &observe_body_motion,
                            expressions_ready ? &invoke_expression_hierarchy : &body_pose::Runtime::invoke_retained_scale))
                            reshade::log::message(reshade::log::level::error, g_eye_gaze.error());
                        else
                        {
                            const bool facial_hooks_ready=expressions_ready&&g_expressions.install_deferred_hook();
                            if(facial_hooks_ready&&!g_expressions.install_material_hook())
                                reshade::log::message(reshade::log::level::warning,
                                    "Uncharted Photo Studio: saved facial material guards did not validate; saved face geometry remains available.");
                            if (facial_hooks_ready && g_expressions.activate())
                                reshade::log::message(reshade::log::level::info,
                                    "Uncharted Photo Studio: complete expression library immediate and deferred facial adapter ready.");
                            else
                                reshade::log::message(reshade::log::level::error,
                                    "Uncharted Photo Studio: custom facial catalog did not validate; native expressions preserved.");
                            if (physics_ready)
                                reshade::log::message(reshade::log::level::info,
                                    "Uncharted Photo Studio: guarded hair and necklace settling hooks ready.");
                            const bool rewind_ready=physics_ready&&g_player_placement.installed()&&
                                g_cinematic_rewind.initialize(g_game_base,quality_image.size,true,g_player_placement.refresh_service())&&
                                g_rewind_coordinator.bind(g_cinematic_rewind,
                                    {nullptr,&arm_rewind_attachments,&poll_rewind_attachments,&cancel_rewind_attachments});
                            // Initialization occurs on ReShade's render thread;
                            // publish only the complete immutable binding to the
                            // native Photo update thread, which owns all requests.
                            g_rewind_ready.store(rewind_ready,std::memory_order_release);
                            reshade::log::message(rewind_ready?reshade::log::level::info:reshade::log::level::error,
                                rewind_ready?"Uncharted Photo Studio: guarded native cutscene rewind ready.":
                                    "Uncharted Photo Studio: native cutscene rewind guards did not validate; ordinary Photo playback preserved.");
                        }
                    }
                }
            }
            if (g_configuration.enable_free_camera && !g_native_taa.install(g_game_base, quality_image.size))
                reshade::log::message(reshade::log::level::error, g_native_taa.error());
            if (!g_dlaa.install(g_game_base, quality_image.size, g_configuration.dlaa))
                reshade::log::message(reshade::log::level::error, g_dlaa.error());
            else
                reshade::log::message(reshade::log::level::info,
                    "Uncharted image quality: DLAA controls ready; preset K requested on native DLSS/DLAA creation.");
        }
        apply_patch_values();
        if (manual_camera_ready) reshade::log::message(reshade::log::level::info,
            "Uncharted Free Camera: cutscene photo mode enabled. Controls: WASD, Q/E, right-mouse look, Shift boost.");
        performance_capture::arm();
        InterlockedExchange(&g_initialization_state, 1);
        return;
    }
    if (state == 1)
    {
        if(g_game_target.load(std::memory_order_acquire)==supported_game::Target::uncharted4)
        {
            performance_capture::poll_request();
            performance_capture::Scope timing(performance_capture::Site::reshade_present);
            report_image_quality_creation();
            return;
        }
        const double switch_now=GetTickCount64()/1000.;
        const bool photo_active=*reinterpret_cast<const volatile std::uint8_t *>(g_game_base+photo_mode_active_rva)!=0;
        g_action_camera.validate_exploration(photo_active);
        const bool switch_down=key_down(g_camera_switch.settings.key);
        const auto switch_cinematic=switch_down?cinematic_state::read_active(g_game_base):std::optional<bool>{false};
        g_camera_switch.tick(switch_now,game_is_foreground()&&switch_cinematic.has_value(),g_reshade_overlay_open.load(std::memory_order_relaxed),
            photo_active,[](int key){return key_down(key);},[&]{
                return !g_camera_switch.toggle.standard()&&g_camera_switch.toggle.weight()==1.f&&
                    g_action_camera.request_exploration(switch_now);
            },switch_cinematic.value_or(false));
        g_action_camera.request_cutscene_hold(g_camera_switch.cutscene.weight());
        g_action_camera.request_weight(g_camera_switch.toggle.weight());
        camera_switch::publish(g_camera_switch.settings,g_camera_switch.toggle,switch_now,g_action_camera.exploration_active(),g_camera_switch.cutscene.weight());
        performance_capture::poll_request();
        performance_capture::Scope timing(performance_capture::Site::reshade_present);
        // Never log routine camera entries from this presentation callback.
        // ReShade flushes log writes synchronously; even throttled messages
        // can stall the frame (see CAMERA-PERFORMANCE.md).
        g_pose_library_bridge.tick();
        g_hand_pose_panel.tick(g_body_pose);
        diagnostic_history::recorder.drain();
        g_thumbnail_window.store(runtime->get_hwnd(),std::memory_order_release);
        report_expression_invalidation();
        finish_face_diagnostic();
        g_photo_folder.set_window(static_cast<HWND>(runtime->get_hwnd()));
        report_image_quality_creation();
        // ReShade can recreate its runtime after a display-mode change.
        if (g_manual_camera_ready.load(std::memory_order_acquire))
            raw_mouse::attach(static_cast<HWND>(runtime->get_hwnd()));
        if (g_configuration.reapply_every_frame)
            apply_patch_values();
    }
}

void on_destroy_effect_runtime(reshade::api::effect_runtime *runtime)
{
    if(g_game_target.load(std::memory_order_acquire)==supported_game::Target::uncharted4)
    {
        g_reshade_overlay_open.store(false,std::memory_order_relaxed);
        return;
    }
    g_pose_library_bridge.close();
    g_camera_switch.capture.cancel();g_camera_switch.toggle.suppress();g_action_camera.request_cutscene_hold(0);
    g_pose_previews.release(runtime);
    // A destroyed overlay cannot continue owning camera or hotkey input.
    // Runtime recreation does not guarantee a matching overlay-close event.
    g_reshade_overlay_open.store(false, std::memory_order_relaxed);
    g_pose_editor_panel.cancel(g_body_pose);
    g_hand_pose_panel.cancel(g_body_pose);
    g_body_pose.cancel_editor_drag();
    g_native_face_panel.cancel();
    g_pose_editor_panel.cancel_thumbnail();
    g_thumbnail_camera.cancel();
    g_native_expressions.cancel();
    diagnostic_history::recorder.drain();
    g_thumbnail_window.store(nullptr,std::memory_order_release);
    g_thumbnail_color.store(reshade::api::color_space::unknown,std::memory_order_release);
    g_photo_folder.clear_window();
    raw_mouse::detach();
}
}

extern "C" __declspec(dllexport) const char *NAME = "Uncharted Chloe Addon";
extern "C" __declspec(dllexport) const char *DESCRIPTION =
    "Photo Studio for Lost Legacy plus U4 image-quality, native AA and ultrawide compatibility.";


BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_addon_module = module;
        DisableThreadLibraryCalls(module);
        if (!reshade::register_addon(module))
            return FALSE;
        reshade::register_event<reshade::addon_event::init_device>(&on_init_device);
        reshade::register_event<reshade::addon_event::init_device>(&shadow_cascade_blend::on_init_device);
        reshade::register_event<reshade::addon_event::destroy_device>(&shadow_cascade_blend::on_destroy_device);
        reshade::register_event<reshade::addon_event::reshade_present>(&on_reshade_present);
        reshade::register_event<reshade::addon_event::reshade_open_overlay>(&on_reshade_open_overlay);
        reshade::register_event<reshade::addon_event::reshade_overlay>(&draw_pose_viewport);
        reshade::register_event<reshade::addon_event::present>(&observe_thumbnail_display);
        reshade::register_event<reshade::addon_event::destroy_effect_runtime>(&on_destroy_effect_runtime);
        reshade::register_event<reshade::addon_event::init_pipeline>(&shader_capture::on_init);
        reshade::register_event<reshade::addon_event::destroy_pipeline>(&shader_capture::on_destroy);
        reshade::register_event<reshade::addon_event::bind_pipeline>(&shader_capture::on_bind);
        reshade::register_event<reshade::addon_event::init_pipeline>(&shadow_cascade_blend::on_init);
        reshade::register_event<reshade::addon_event::destroy_pipeline>(&shadow_cascade_blend::on_destroy);
        reshade::register_event<reshade::addon_event::bind_pipeline>(&shadow_cascade_blend::on_bind);
        reshade::register_event<reshade::addon_event::init_resource>(&shadow_telemetry::on_init);
        reshade::register_event<reshade::addon_event::destroy_resource>(&shadow_telemetry::on_destroy);
        reshade::register_overlay("Photo Studio", &draw_photo_studio);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        performance_capture::shutdown();
        reshade::unregister_addon(module);
    }
    return TRUE;
}
