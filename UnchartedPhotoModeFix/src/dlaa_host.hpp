#pragma once

#include "dlaa_refresh_runtime.hpp"

namespace dlaa_host
{
namespace detail
{
// All hook targets and their state outlive ReShade effect-runtime recreation.
// The module is pinned before activation. No callback depends on the lifetime
// of a UI object or on a Runtime instance's address.
struct Context
{
    std::uintptr_t base = 0;
    std::size_t image_size = 0;
    dlaa_runtime::GetUI original_get = nullptr;
    dlaa_runtime::CreateFeature original_create = nullptr;
    dlaa_runtime::SetUI native_set = nullptr;
    dlaa_runtime::Layout layout = dlaa_runtime::lost_legacy_layout;
    volatile LONG owner = 0, ready = 0;
    dlaa_refresh::Runtime refresh;
    dlaa_runtime::PublishedCreation creation;
    std::atomic<int> render_percent{100};
};
inline Context context;

inline bool read_bytes(std::uintptr_t address, void *destination, std::size_t size)
{
    const DWORD previous_error = GetLastError();
    SIZE_T copied = 0;
    const bool result = ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address),
                                          destination, size, &copied) && copied == size;
    SetLastError(previous_error);
    return result;
}

inline void *native_parameters()
{
    void *value = nullptr;
    return read_bytes(context.base + context.layout.parameters, &value, sizeof(value)) ? value : nullptr;
}

inline dlaa_runtime::Result hooked_get(void *parameters, const char *name, unsigned int *output)
{
    const auto original = context.original_get;
    if (InterlockedCompareExchange(&context.ready, 0, 0) == 0)
        return original(parameters, name, output);

    thread_local dlaa_runtime::Query query;
    DWORD original_error = GetLastError();
    bool first = true;
    const auto forward = [&](void *params, const char *key, unsigned int *value)
    {
        const auto result = original(params, key, value);
        if (first) { original_error = GetLastError(); first = false; }
        return result;
    };
    const auto result = dlaa_runtime::get_ui(query, context.refresh.active_native_request(),
        native_parameters(), forward, parameters, name, output,context.render_percent.load(std::memory_order_acquire));
    SetLastError(original_error);
    return result;
}

inline dlaa_runtime::Result hooked_create(void *command_list, std::uint32_t feature,
                                         void *parameters, void **handle)
{
    const auto original = context.original_create;
    if (InterlockedCompareExchange(&context.ready, 0, 0) == 0)
        return original(command_list, feature, parameters, handle);

    const auto ticket = context.refresh.dispatched_ticket();
    const auto entry_error = GetLastError();
    DWORD original_error = entry_error;
    const auto forward = [&](void *command, std::uint32_t kind, void *params, void **out)
    {
        SetLastError(entry_error);
        const auto result = original(command, kind, params, out);
        original_error = GetLastError();
        return result;
    };
    dlaa_runtime::CreationReport report;
    const auto result = dlaa_runtime::create_feature(report, native_parameters(), forward,
        context.original_get, context.native_set, command_list, feature, parameters, handle);
    if (report.observed)
    {
        context.creation.publish(report);
        context.refresh.creation_finished(ticket, report,context.render_percent.load(std::memory_order_acquire));
        // An optimal-size query could have completed before the readiness gate
        // opened, followed by creation afterward. Only the initial generation
        // gets automatic recovery, only after successful creation, and the CAS
        // cannot replace a newer UI request. No native engine function is called.
        if ((ticket >> 1) == 1 && report.result == dlaa_runtime::success && report.handle_created &&
            context.refresh.snapshot().last_request_failed())
            context.refresh.retry_current(ticket);
    }
    SetLastError(original_error);
    return result;
}

inline bool range_valid(std::uintptr_t base, std::size_t image_size, std::uintptr_t rva,
                        std::size_t length, bool executable)
{
    if (base < 0x10000 || rva > image_size || length > image_size - rva ||
        image_size > (std::numeric_limits<std::uintptr_t>::max)() - base)
        return false;
    auto cursor = base + rva;
    const auto end = cursor + length;
    while (cursor < end)
    {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void *>(cursor), &region, sizeof(region)) ||
            region.State != MEM_COMMIT || (region.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            return false;
        constexpr DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
            PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        constexpr DWORD code = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if (!(region.Protect & readable) || (executable && !(region.Protect & code))) return false;
        const auto region_end = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
        if (region_end <= cursor) return false;
        cursor = region_end < end ? region_end : end;
    }
    return true;
}

inline bool write_u32(std::uintptr_t address, std::uint32_t value)
{
    MEMORY_BASIC_INFORMATION region{};
    if(!VirtualQuery(reinterpret_cast<void *>(address),&region,sizeof(region))||region.State!=MEM_COMMIT||
       (region.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
    constexpr DWORD writable=PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY;
    if(!(region.Protect&writable))return false;
    InterlockedExchange(reinterpret_cast<volatile LONG *>(address),static_cast<LONG>(value));
    return true;
}

inline bool supported(std::uintptr_t base, std::size_t image_size, const dlaa_runtime::Layout &layout)
{
    struct Range { std::uintptr_t rva; std::size_t size; bool executable; };
    const Range ranges[] = {
        {layout.get_ui, 0x52, true}, {layout.set_ui, 0x52, true},
        {layout.create_feature, 0x69, true}, {layout.guard_parameters, 7, true},
        {layout.guard_create_1, 5, true}, {layout.guard_create_2, 5, true},
        {layout.refresh_sequence, 52, true}, {layout.refresh_call, 5, true}, {layout.refresh_test, 4, true},
        {layout.parameters, 8, false}, {layout.feature_handle, 8, false},
        {layout.upscale_mode, 4, false}, {layout.dlss_quality, 4, false},
        {layout.input_dimensions, 8, false}, {layout.output_dimensions, 8, false}
    };
    for (const auto &range : ranges)
        if (!range_valid(base, image_size, range.rva, range.size, range.executable)) return false;
    return dlaa_runtime::supported_layout(base, layout, read_bytes);
}
} // namespace detail

class Runtime
{
public:
    Runtime() = default;
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    bool install(std::uintptr_t base, std::size_t image_size, bool saved_native,
                 const dlaa_runtime::Layout &layout=dlaa_runtime::lost_legacy_layout)
    {
        if (attempted_) return installed_ && base == detail::context.base;
        attempted_ = true;
        auto &ctx = detail::context;
        if (!detail::supported(base, image_size, layout))
            return fail("DLAA native image ranges or NGX signatures did not validate.");
        if (InterlockedCompareExchange(&ctx.owner, 1, 0) != 0)
            return fail("DLAA already has a process-lifetime owner.");
        const auto initialized = MH_Initialize();
        if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED)
            return fail("DLAA could not initialize the existing hook library.");

        auto *get_target = reinterpret_cast<void *>(base + layout.get_ui);
        auto *create_target = reinterpret_cast<void *>(base + layout.create_feature);
        void *get_trampoline = nullptr, *create_trampoline = nullptr;
        if (MH_CreateHook(get_target, reinterpret_cast<void *>(&detail::hooked_get), &get_trampoline) != MH_OK)
            return fail("DLAA GetUI hook preparation failed.");
        if (MH_CreateHook(create_target, reinterpret_cast<void *>(&detail::hooked_create), &create_trampoline) != MH_OK)
        {
            MH_RemoveHook(get_target); // Never enabled, so no caller can hold it.
            return fail("DLAA CreateFeature hook preparation failed.");
        }
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&detail::hooked_get), &pinned))
        {
            MH_RemoveHook(create_target);
            MH_RemoveHook(get_target);
            return fail("DLAA could not pin its module; no hooks enabled.");
        }
        ctx.base = base;
        ctx.image_size = image_size;
        ctx.layout = layout;
        ctx.original_get = reinterpret_cast<dlaa_runtime::GetUI>(get_trampoline);
        ctx.original_create = reinterpret_cast<dlaa_runtime::CreateFeature>(create_trampoline);
        ctx.native_set = reinterpret_cast<dlaa_runtime::SetUI>(base + layout.set_ui);
        // Route both native DLAA and OptiScaler replacement backends through
        // the game's existing DLSS input contract. This is a validated native
        // option field, not a device/driver setting, and avoids a manual menu
        // prerequisite on the first launch.
        if(saved_native&&(!detail::write_u32(base+layout.upscale_mode,1)||
                          !detail::write_u32(base+layout.dlss_quality,1)))
        {
            MH_RemoveHook(create_target);MH_RemoveHook(get_target);
            return fail("Native AA could not select the game's DLSS input path.");
        }
        if (!ctx.refresh.install(base, image_size, saved_native, layout))
        {
            MH_RemoveHook(create_target);
            MH_RemoveHook(get_target);
            return fail(ctx.refresh.error());
        }
        if (MH_EnableHook(get_target) != MH_OK || MH_EnableHook(create_target) != MH_OK)
        {
            // Some threads may already be inside a pass-through hook. Retain
            // both trampolines and the pin; removing them could free live code.
            MH_DisableHook(get_target);
            MH_DisableHook(create_target);
            return fail("DLAA activation failed; retained hooks remain pass-through.");
        }
        installed_ = true;
        InterlockedExchange(&ctx.ready, 1);
        ctx.refresh.activate();
        void *existing_handle = nullptr;
        if (detail::read_bytes(base + layout.feature_handle, &existing_handle, sizeof(existing_handle)) &&
            existing_handle)
            ctx.refresh.retry_current(saved_native ? 3 : 2);
        error_ = nullptr;
        return true;
    }

    bool request(bool native) { return ready() && detail::context.refresh.request(native); }
    // The optimal query latches both scaled dimensions together. A UI edit
    // only queues renderer-owned recreation; it never resizes live resources.
    bool set_render_percent(int percent) {
        percent=render_scale::clamp_percent(percent);
        if(detail::context.render_percent.exchange(percent,std::memory_order_acq_rel)==percent)return true;
        return !ready() || detail::context.refresh.request(true,true);
    }
    int render_percent() const {return detail::context.render_percent.load(std::memory_order_acquire);}
    bool ready() const
    {
        return installed_ && InterlockedCompareExchange(&detail::context.ready, 0, 0) == 1;
    }
    bool requested_native() const { return dlaa_refresh::native_mode(refresh_snapshot().requested); }
    bool active_native_request() const { return detail::context.refresh.active_native_request(); }
    dlaa_refresh::Snapshot refresh_snapshot() const { return detail::context.refresh.snapshot(); }
    bool creation_snapshot(dlaa_runtime::CreationReport &report) const
    {
        return ready() && detail::context.creation.snapshot(report) && report.observed;
    }
    const char *error() const { return error_; }

private:
    bool attempted_ = false, installed_ = false;
    const char *error_ = "DLAA has not been installed.";
    bool fail(const char *message) { error_ = message; return false; }
};
} // namespace dlaa_host
