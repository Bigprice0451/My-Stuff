#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "../../UnchartedPhotoModeFix/src/supported_game.hpp"
#define ImTextureID ImU64
#include "../../UnchartedPhotoModeFix/third_party/imgui/imgui.h"
#include <reshade.hpp>
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include "gear_policy.hpp"
#include "waist_controls.hpp"
#include "../../UnchartedPhotoModeFix/src/accessory_visibility.hpp"

namespace
{
using Address = std::uintptr_t;
using InheritVisibility = void (*)(void *, void *);
HMODULE addon_module = nullptr;
Address game_base = 0;
InheritVisibility original_inherit = nullptr;
std::atomic_bool attempted = false, ready = false;
std::atomic_bool hide_waist = false, hide_holstered = false, hide_held_in_photo = false;
std::atomic<waist_accessories::Mask> hidden_waist_items=0;
waist_accessories::Mask effective_waist_items()
{ return waist_accessories::effective(hide_waist.load(std::memory_order_relaxed),hidden_waist_items.load(std::memory_order_relaxed)); }
std::atomic<std::uint64_t> hidden_updates = 0;
std::atomic<accessory::visibility::Filter> accessory_visibility_filter{nullptr};
std::atomic<const char *> status = "Waiting for the first game frame.";

// This is an exact-build integration. No guessed offsets on other versions.
constexpr Address inherit_visibility_rva = 0x1754da0;
constexpr std::array<unsigned char, 20> inherit_code{
    0x4c,0x8b,0xd1,0x48,0x85,0xd2,0x74,0x0e,0x48,0x3b,0xd1,0x74,0x09,
    0x0f,0xb6,0x42,0x1d,0x22,0x42,0x1c};

std::filesystem::path module_path(HMODULE module)
{
    std::wstring path(32768, L'\0');
    const DWORD count = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!count || count >= path.size()) return {};
    path.resize(count);
    return path;
}

// Secondary object links use guarded reads. The visibility controller itself
// is a live engine argument while this native callback executes.
template<class T> T read(Address address)
{
    T value{};
    SIZE_T count = 0;
    if (!address || !ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(address),
                                     &value, sizeof(value), &count) || count != sizeof(value)) return {};
    return value;
}

Address resolve(Address handle)
{
    const auto indirect = read<Address>(handle);
    const auto generation = read<std::uint32_t>(handle + 8);
    if (!indirect || !generation) return 0;
    const auto entity = read<Address>(indirect + 8);
    return entity && read<std::uint32_t>(entity + 0xbc) == generation ? entity : 0;
}

bool owned_controller(Address player, Address offset, Address vtable, Address &controller)
{
    controller = read<Address>(player + offset);
    return controller && read<Address>(controller) == game_base + vtable &&
           read<Address>(controller + 0x108) == player;
}

std::uint32_t attachment_tag(Address entity, Address player)
{
    if (resolve(entity + 0x4e0) != player) return 0;
    const auto table = read<Address>(player + 0x1e0);
    if (!table) return 0;
    const auto count = read<std::uint32_t>(table + 4);
    const auto entries = read<Address>(table + 8);
    const auto index = read<std::uint8_t>(entity + 0x688);
    if (!entries || !count || count > 256 || index >= count) return 0;
    return read<std::uint32_t>(entries + index * 0x30 + 0x20);
}

bool has_stowed_attachment(Address entity, Address player)
{
    return chloe_gear::is_stowed_tool_attachment(attachment_tag(entity, player));
}

bool is_owned_stowed_piton(Address visual, Address player)
{
    const auto controller = read<Address>(player + 0x1fc0);
    if (!controller || read<Address>(controller) != game_base + 0x2a34280 ||
        read<Address>(controller + 8) != player) return false;
    const auto table = read<Address>(player + 0x1b10);
    if (!table || read<Address>(table) != game_base + 0x2904088) return false;
    const auto count = read<std::uint32_t>(table + 0x58);
    const auto entries = read<Address>(table + 0x60);
    if (!entries || !count || count > 64) return false;
    // Native prop lookup 1E62AE0 uses this table, handle +8 and alias +20.
    // Resolve rather than call it: the native fallback can mutate the scene.
    for (unsigned index = 0; index < count; ++index)
    {
        const auto entry = entries + index * 0x28;
        const auto entity = resolve(entry + 8);
        if (!entity || read<Address>(entity + 0x198) != visual) continue;
        if (read<Address>(entity) != game_base + 0x290db20 ||
            read<std::uint32_t>(entity + 0x170) != 0x43c7ca77) return false;
        const auto alias = read<Address>(entry + 0x20);
        if (!alias) return false;
        const auto name = read<std::array<char, 24>>(read<Address>(alias + 0x20));
        const bool holstered = std::strncmp(name.data(), "piton-holstered", 15) == 0 ||
                               std::strncmp(name.data(), "piton-holstered-2", 17) == 0;
        return holstered && chloe_gear::is_stowed_piton_attachment(attachment_tag(entity, player));
    }
    return false;
}

bool should_hide(Address visual, waist_accessories::Mask waist, bool holstered, bool held)
{
    // A visual controller's first pointer is its art instance, NOT an entity.
    // Resolve the small owned inventory from the authoritative player handle;
    // compare visual pointers only after resolving live, generation-safe gear.
    const auto player = resolve(game_base + 0x3eebe80);
    if (!player || read<Address>(player) != game_base + 0x2a4bfe8 ||
        read<std::uint32_t>(player + 0x170) != 0x3f334972) return false;
    if ((waist&waist_accessories::piton) && is_owned_stowed_piton(visual, player)) return true;
    Address controller = 0;
    if ((waist&waist_accessories::rope_coil) && owned_controller(player, 0x1e58, 0x2a216c8, controller))
    {
        const auto coil = resolve(controller + 0x570);
        if (coil && read<Address>(coil + 0x198) == visual)
            return read<Address>(coil) == game_base + 0x29b42d8 &&
                   read<std::uint32_t>(coil + 0x170) == 0x839bf77d &&
                   resolve(coil + 0x1280) == player;
    }
    // Native flashlight state update (RVA E35FB0) resolves this global handle
    // and switches between flashlightAttach and the controller's hand tag.
    // The owning controller and current parent both must be this Chloe.
    controller = read<Address>(player + 0x1ff0);
    if ((waist&waist_accessories::flashlight) && controller && read<Address>(controller) == game_base + 0x2a23ea8 &&
        read<Address>(controller + 8) == player)
    {
        const auto flashlight = resolve(game_base + 0x3ecea68);
        if (flashlight && read<Address>(flashlight + 0x198) == visual)
            return read<Address>(flashlight) == game_base + 0x2b9d060 &&
                   read<std::uint32_t>(flashlight + 0x170) == 0x6cc50261 &&
                   has_stowed_attachment(flashlight, player);
    }
    if (!owned_controller(player, 0x1d88, 0x2a47f90, controller)) return false;
    struct Handle { Address indirect; std::uint32_t generation, padding; };
    static_assert(sizeof(Handle) == 0x10);
    // One bounded read instead of dozens of system calls for empty slots.
    const auto inventory = read<std::array<Handle, 23>>(controller + 0x148);
    for (const auto handle : inventory)
    {
        if (!handle.indirect || !handle.generation) continue;
        const auto entity = read<Address>(handle.indirect + 8);
        if (!entity || read<std::uint32_t>(entity + 0xbc) != handle.generation ||
            read<Address>(entity + 0x198) != visual) continue;
        const auto vtable = read<Address>(entity);
        // ProcessWeaponBase includes the grappling hook. Only ProcessWeapon
        // is eligible for held-gun hiding; active traversal tools stay visible.
        const bool weapon = vtable == game_base + 0x2a9bf48;
        return (weapon || vtable == game_base + 0x2a9a630) &&
               chloe_gear::hide_inventory_item(attachment_tag(entity, player), weapon, waist, holstered, held, true);
    }
    return false;
}

void inherit_visibility_hook(void *controller, void *parent)
{
    // Let the engine reconstruct its inherited mask on EVERY call. This is
    // the restoration path when an item is drawn, dropped, transferred, or
    // the option is switched off. Never cache an entity or force visibility on.
    original_inherit(controller, parent);
    if (!controller) return;
    const auto visual = reinterpret_cast<Address>(controller);
    const auto accessory_filter=accessory_visibility_filter.load(std::memory_order_acquire);
    const bool hidden_accessory=accessory_filter&&accessory_filter(visual);
    const auto waist = effective_waist_items();
    const bool holstered = hide_holstered.load(std::memory_order_relaxed);
    const bool hide_held = hide_held_in_photo.load(std::memory_order_relaxed) &&
                           read<std::uint8_t>(game_base + 0x3ec258c) == 1;
    if (!hidden_accessory && (!(waist || holstered || hide_held) || !should_hide(visual, waist, holstered, hide_held))) return;
    const auto entries = *reinterpret_cast<Address *>(visual + 8);
    const auto count = *reinterpret_cast<std::uint32_t *>(visual + 0x14);
    if (!entries || !count || count > 64) return;
    // This derived parent mask is rebuilt by the hooked routine, and also
    // gates the engine's other visibility writers later in the same frame.
    // Native own masks, hide-character settings, gameplay state and assets
    // remain authoritative. All allocated LOD records use the same mask.
    *reinterpret_cast<std::uint8_t *>(visual + 0x1d) = 0;
    for (unsigned index = 0; index < count; ++index)
    {
        const auto entry = entries + index * 0x250;
        const auto lod_count = *reinterpret_cast<std::uint8_t *>(entry + 0x242);
        if (lod_count > 12) continue;
        for (unsigned lod = 0; lod < lod_count; ++lod)
        {
            const auto record = entry + lod * 0x20;
            const auto draw = *reinterpret_cast<Address *>(record);
            if (draw && *reinterpret_cast<Address *>(record + 0x10))
                *reinterpret_cast<std::uint8_t *>(draw + 0x1a0) = 0;
        }
    }
    hidden_updates.fetch_add(1, std::memory_order_relaxed);
}

void report(const char *message, bool error = false)
{
    status = message;
    reshade::log::message(error ? reshade::log::level::error : reshade::log::level::info, message);
    std::ofstream file(module_path(addon_module).parent_path() / "UnchartedChloeGear.log", std::ios::trunc);
    file << "Process: " << GetCurrentProcessId() << '\n' << message << '\n';
}

void initialize(reshade::api::effect_runtime *)
{
    if (attempted.exchange(true)) return;
    try
    {
        const auto &identity = supported_game::current_inspection();
        if (identity.check == supported_game::Check::wrong_name || identity.target == supported_game::Target::uncharted4)
        { status = "Inactive outside Lost Legacy."; return; }
        if (identity.target != supported_game::Target::lost_legacy)
        { report(supported_game::current_message().c_str(), true); return; }
        game_base = reinterpret_cast<Address>(GetModuleHandleW(nullptr));
        auto *target = reinterpret_cast<void *>(game_base + inherit_visibility_rva);
        if (std::memcmp(target, inherit_code.data(), inherit_code.size()))
        { report("Chloe gear verified the game file, but the loaded gear visibility function differs. Check for another gear mod and restart.", true); return; }
        const auto ini = module_path(addon_module).parent_path() / "UnchartedChloeGear.ini";
        // Preserve existing users' combined choice when upgrading; new keys
        // supersede it independently as soon as either checkbox is changed.
        const auto legacy = GetPrivateProfileIntW(L"Gear", L"HideStowedGear", 0, ini.c_str());
        hide_waist.store(GetPrivateProfileIntW(L"Gear", L"HideWaistAccessories", legacy, ini.c_str()) != 0);
        waist_accessories::Mask individual=0;
        for(const auto &item:waist_accessories::items)
            if(GetPrivateProfileIntW(L"Gear",item.key,0,ini.c_str()))individual|=item.bit;
        hidden_waist_items.store(individual,std::memory_order_relaxed);
        hide_holstered.store(GetPrivateProfileIntW(L"Gear", L"HideHolsteredWeapons", legacy, ini.c_str()) != 0);
        hide_held_in_photo.store(GetPrivateProfileIntW(L"Gear", L"HideHeldWeaponInPhotoMode", 0, ini.c_str()) != 0);
        if (MH_Initialize() != MH_OK)
        { report("Chloe gear: hook initialization failed; nothing changed.", true); return; }
        if (MH_CreateHook(target, reinterpret_cast<void *>(&inherit_visibility_hook),
                          reinterpret_cast<void **>(&original_inherit)) != MH_OK)
        { MH_Uninitialize(); report("Chloe gear: hook preparation failed; nothing changed.", true); return; }
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&inherit_visibility_hook), &pinned) ||
            MH_EnableHook(target) != MH_OK)
        { MH_RemoveHook(target); MH_Uninitialize(); report("Chloe gear: hook activation failed; nothing changed.", true); return; }
        ready.store(true);
        report("Chloe gear: instance visibility filter installed for the supported Lost Legacy build.");
    }
    catch (const std::exception &) { report("Chloe gear: initialization could not read its files.", true); }
}

bool save_option(const wchar_t *key, bool value, std::atomic_bool &option)
{
    try
    {
        const auto ini = module_path(addon_module).parent_path() / "UnchartedChloeGear.ini";
        if (!WritePrivateProfileStringW(L"Gear", key, value ? L"1" : L"0", ini.c_str())) return false;
        option.store(value, std::memory_order_relaxed);
        return true;
    }
    catch (const std::exception &) { return false; }
}

bool save_waist_item(const waist_accessories::Item &item,bool value)
{
    try
    {
        const auto ini=module_path(addon_module).parent_path()/"UnchartedChloeGear.ini";
        if(!WritePrivateProfileStringW(L"Gear",item.key,value?L"1":L"0",ini.c_str()))return false;
        if(value)hidden_waist_items.fetch_or(item.bit,std::memory_order_relaxed);
        else hidden_waist_items.fetch_and(~item.bit,std::memory_order_relaxed);
        return true;
    }
    catch(const std::exception &){return false;}
}

void draw_equipment_controls()
{
    ImGui::PushID("ChloeEquipmentControls");
    ImGui::TextUnformatted("Equipment visibility");
    ImGui::BeginDisabled(!ready.load(std::memory_order_acquire));
    bool holstered = hide_holstered.load(std::memory_order_relaxed);
    bool held = hide_held_in_photo.load(std::memory_order_relaxed);
    static bool save_failed = false;
    chloe_gear::draw_waist_controls(
        []{return hide_waist.load(std::memory_order_relaxed);},
        []{return hidden_waist_items.load(std::memory_order_relaxed);},
        [](bool value){return save_option(L"HideWaistAccessories",value,hide_waist);},
        &save_waist_item,save_failed);
    if (ImGui::Checkbox("Hide holstered weapons (pistol and back weapon)", &holstered))
        save_failed = !save_option(L"HideHolsteredWeapons", holstered, hide_holstered);
    if (ImGui::Checkbox("Hide held weapon in Photo Mode", &held))
        save_failed = !save_option(L"HideHeldWeaponInPhotoMode", held, hide_held_in_photo);
    ImGui::EndDisabled();
    ImGui::TextWrapped("Settings save automatically. Held weapons return when you leave Photo Mode.");
    if (!ready.load(std::memory_order_acquire)) ImGui::TextWrapped("%s", status.load());
    if (save_failed) ImGui::TextWrapped("Could not save the setting. Check write access to UnchartedChloeGear.ini.");
    ImGui::PopID();
}

void draw_controls(reshade::api::effect_runtime *)
{
    draw_equipment_controls();
}
}

extern "C" __declspec(dllexport) const char *NAME = "Chloe Equipment Visibility";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Chloe equipment visibility and an independent Photo Mode held-weapon option.";


extern "C" __declspec(dllexport) void UnchartedChloeGear_DrawControlsV1(std::uint32_t version)
{
    if (version == 1) draw_equipment_controls();
}

extern "C" __declspec(dllexport) bool UnchartedChloeGear_WaistHiddenV1()
{
    return ready.load(std::memory_order_acquire) && hide_waist.load(std::memory_order_relaxed);
}

extern "C" __declspec(dllexport) std::uint32_t UnchartedChloeGear_WaistHiddenMaskV1()
{
    return ready.load(std::memory_order_acquire)?effective_waist_items():0;
}

extern "C" __declspec(dllexport) bool UnchartedChloeGear_RegisterAccessoryVisibilityV1(
    std::uint32_t version,accessory::visibility::Filter filter)
{
    if(version!=accessory::visibility::version||!ready.load(std::memory_order_acquire)||!filter)return false;
    HMODULE pinned=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(filter),&pinned))return false;
    auto expected=accessory::visibility::Filter{};
    return accessory_visibility_filter.compare_exchange_strong(expected,filter,std::memory_order_acq_rel)||expected==filter;
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        addon_module = module;
        DisableThreadLibraryCalls(module);
        if (!reshade::register_addon(module)) return FALSE;
        reshade::register_event<reshade::addon_event::reshade_present>(&initialize);
        reshade::register_overlay(nullptr, &draw_controls);
    }
    else if (reason == DLL_PROCESS_DETACH) reshade::unregister_addon(module);
    return TRUE;
}
