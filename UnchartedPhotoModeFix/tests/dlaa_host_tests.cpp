#include "../src/dlaa_host.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" void dlaa_refresh_test_call(void *, std::uint64_t, std::uint64_t, void *, std::uint64_t *);
namespace
{
std::uintptr_t image_base = 0;
const dlaa_runtime::Layout *test_layout = &dlaa_runtime::lost_legacy_layout;
unsigned int enable_count = 0, fail_enable = 0, creations = 0;
bool require_k = true;
struct Parameters { std::unordered_map<std::string, unsigned int> values; } params, foreign;
void require(bool condition, const char *message)
{
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
dlaa_runtime::Result fake_get(void *opaque, const char *name, unsigned int *output)
{
    auto &values = static_cast<Parameters *>(opaque)->values;
    const auto found = values.find(name);
    SetLastError(std::strcmp(name, "OutWidth") == 0 ? 77 : 88);
    if (found == values.end()) return 0xBAD00010;
    *output = found->second;
    return 1;
}
void fake_set(void *opaque, const char *name, unsigned int value)
{
    static_cast<Parameters *>(opaque)->values[name] = value;
    SetLastError(99);
}
dlaa_runtime::Result fake_create(void *, std::uint32_t feature, void *opaque, void **handle)
{
    require(GetLastError() == 123, "creation sees caller's last error");
    if (feature == 1 && opaque == &params)
    {
        ++creations;
        for (const auto *key : dlaa_runtime::preset_names)
            if (require_k) require(params.values[key] == 11, "K reaches real creation parameters");
    }
    *handle = opaque;
    *reinterpret_cast<void **>(image_base + test_layout->feature_handle) = opaque;
    SetLastError(456);
    return 1;
}
void bytes(std::uint8_t *image, std::uintptr_t rva, std::initializer_list<std::uint8_t> value)
{
    std::memcpy(image + rva, value.begin(), value.size());
}
void absolute_jump(std::uint8_t *destination, const void *target)
{
    const std::uint8_t prefix[6] = {0xFF,0x25,0,0,0,0};
    std::memcpy(destination, prefix, 6);
    std::memcpy(destination + 6, &target, 8);
}
void fixture_wrapper(std::uint8_t *image, std::uintptr_t rva, const auto &prologue,
                     std::uintptr_t island, const void *target)
{
    std::memcpy(image + rva, prologue.data(), prologue.size());
    image[rva + 15] = 0xE9;
    const auto offset = static_cast<std::int32_t>(island - (rva + 20));
    std::memcpy(image + rva + 16, &offset, 4);
    absolute_jump(image + island, target);
}
}

// Failure injection wraps only the isolated test's MinHook entry point.
extern "C" MH_STATUS WINAPI __real_MH_EnableHook(LPVOID target);
extern "C" MH_STATUS WINAPI __wrap_MH_EnableHook(LPVOID target)
{
    ++enable_count;
    return fail_enable == enable_count ? MH_ERROR_MEMORY_PROTECT : __real_MH_EnableHook(target);
}

int main(int argc, char **argv)
{
    const std::string scenario = argc > 1 ? argv[1] : "cold";
    const bool u4 = argc > 2 && std::string(argv[2]) == "u4";
    test_layout = u4 ? &dlaa_runtime::uncharted4_layout : &dlaa_runtime::lost_legacy_layout;
    const auto &layout = *test_layout;
    constexpr std::size_t image_size = 0x6C00000;
    auto *image = static_cast<std::uint8_t *>(VirtualAlloc(nullptr, image_size,
        MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    require(image != nullptr, "test-only image allocated");
    image_base = reinterpret_cast<std::uintptr_t>(image);
    fixture_wrapper(image, layout.get_ui, dlaa_runtime::get_ui_prologue,
        0x2000, reinterpret_cast<const void *>(&fake_get));
    fixture_wrapper(image, layout.set_ui, dlaa_runtime::get_ui_prologue,
        0x2020, reinterpret_cast<const void *>(&fake_set));
    fixture_wrapper(image, layout.create_feature, dlaa_runtime::create_feature_prologue,
        0x2040, reinterpret_cast<const void *>(&fake_create));
    const auto copy = [&](std::uintptr_t rva, const auto &value)
    { std::memcpy(image + rva, value.data(), value.size()); };
    bytes(image, layout.get_ui + 0x21, {0x48,0x8B,0x58,0x60});
    bytes(image, layout.set_ui + 0x21, {0x48,0x8B,0x58,0x20});
    copy(layout.create_feature + 0x1A, layout.create_parameter_load);
    copy(layout.guard_parameters, layout.guard_parameter_load);
    copy(layout.guard_create_1, layout.guard_create_call_1);
    copy(layout.guard_create_2, layout.guard_create_call_2);
    copy(layout.refresh_sequence, layout.refresh_sequence_bytes);
    copy(layout.refresh_hook, layout.refresh_hook_bytes);
    image[layout.refresh_hook + layout.refresh_hook_bytes.size()] = 0xC3;
    copy(layout.refresh_call, layout.refresh_call_bytes);
    bytes(image, layout.refresh_test, {0x41,0xF6,0xC4,0x02});
    *reinterpret_cast<void **>(image + layout.parameters) = &params;
    *reinterpret_cast<std::uint32_t *>(image + layout.upscale_mode) = 1;
    *reinterpret_cast<std::uint32_t *>(image + layout.dlss_quality) = 1;
    if (scenario == "late") *reinterpret_cast<void **>(image + layout.feature_handle) = &params;
    if (scenario == "bad-refresh") image[layout.refresh_hook + 6] ^= 1;
    if (scenario == "partial-enable") fail_enable = 3;
    FlushInstructionCache(GetCurrentProcess(), image, image_size);

    dlaa_host::Runtime invalid;
    require(!invalid.install(image_base, 16, true, layout), "image range failure changes nothing");
    dlaa_host::Runtime runtime;
    const bool installed = runtime.install(image_base, image_size, true, layout);
    const bool failure_scenario = scenario == "bad-refresh" || scenario == "partial-enable";
    require(installed != failure_scenario, runtime.error() ? runtime.error() : "unexpected installation result");
    if (failure_scenario)
    {
        require(!runtime.ready() && !runtime.request(true), "failure does not expose an active feature");
        require(std::memcmp(image + layout.get_ui, dlaa_runtime::get_ui_prologue.data(), 15) == 0 &&
            std::memcmp(image + layout.create_feature, dlaa_runtime::create_feature_prologue.data(), 15) == 0,
            "typed hook targets restored or never enabled");
        if (scenario == "partial-enable")
        {
            params.values = {{"OutWidth", 2293}};
            unsigned int width = 0;
            require(dlaa_host::detail::context.original_get(&params, "OutWidth", &width) == 1 && width == 2293,
                    "previously enabled trampoline remains allocated and callable");
            require(dlaa_refresh::dlaa_refresh_hook_state.enabled == 0, "refresh remains pass-through");
        }
        std::printf("DLAA host %s guards and safe cleanup passed\n", scenario.c_str());
        return 0;
    }
    require(runtime.ready() && runtime.requested_native(), "ready persisted request");
    require(runtime.install(image_base, image_size, true, layout), "same host installation idempotent");
    std::vector<std::uint8_t> previous(0x11520);
    *reinterpret_cast<std::uint32_t *>(previous.data() + (u4 ? 0x114B0 : 0x11510)) = 1;
    const auto dispatch = [&](std::uint64_t expected)
    {
        std::uint64_t result[7]{};
        dlaa_refresh_test_call(previous.data(), 1, 1, image + layout.refresh_hook, result);
        require(result[0] == expected, "host request reaches native rebuild decision");
    };
    const auto get = reinterpret_cast<dlaa_runtime::GetUI>(image + layout.get_ui);
    const auto create = reinterpret_cast<dlaa_runtime::CreateFeature>(image + layout.create_feature);
    const auto create_now = [&]
    {
        void *handle = nullptr;
        SetLastError(123);
        require(create(nullptr, 1, &params, &handle) == 1 && handle == &params, "native creation forwarded");
        require(GetLastError() == 456, "native creation last error preserved");
    };
    if (scenario == "startup-race")
    {
        params.values = {{"Width",2293},{"Height",960},{"OutWidth",3440},{"OutHeight",1440}};
        create_now();
        require(runtime.refresh_snapshot().requested == 5 && runtime.refresh_snapshot().dispatched == 3,
                "pre-enable optimal size gets exactly one recovery ticket");
    }
    dispatch(scenario == "late" || scenario == "startup-race" ? 6 : 0);
    params.values = {{"Width",3440},{"Height",1440},{"OutWidth",2293},{"OutHeight",960}};
    unsigned int input_width = 0, input_height = 0;
    require(get(&params, "OutWidth", &input_width) == 1 && input_width == 3440 && GetLastError() == 77,
            "installed native GetUI hook supplies native width and original error");
    require(get(&params, "OutHeight", &input_height) == 1 && input_height == 1440, "installed native height");
    params.values = {{"Width",input_width},{"Height",input_height},{"OutWidth",3440},{"OutHeight",1440}};
    create_now();
    dlaa_runtime::CreationReport report;
    require(runtime.creation_snapshot(report) && report.native_resolution_created() && report.preset_readback_mask == 63,
            "coherent native creation report with all K hints");
    require(!runtime.refresh_snapshot().pending(), "host acknowledges matching creation");
    void *foreign_handle = nullptr;
    SetLastError(123);
    create(nullptr, 2, &foreign, &foreign_handle);
    require(runtime.creation_snapshot(report) && report.native_resolution_created() && report.preset_readback_mask == 63,
            "foreign feature cannot overwrite successful current report");
    require(runtime.request(false), "disable queued");
    dispatch(6);
    params.values = {{"Width",3440},{"Height",1440},{"OutWidth",2293},{"OutHeight",960}};
    require(get(&params, "OutWidth", &input_width) == 1 && input_width == 2293, "ordinary DLSS width restored");
    get(&params, "OutHeight", &input_height);
    params.values = {{"Width",input_width},{"Height",input_height},{"OutWidth",3440},{"OutHeight",1440}};
    create_now();
    require(runtime.creation_snapshot(report) && !report.native_resolution_created() && report.preset_readback_mask == 63 &&
            !runtime.refresh_snapshot().pending(), "ordinary DLSS preserves K and acknowledges disable");
    for(int percent:{67,58,50,73,1,100,150,-20}) {
        require(runtime.set_render_percent(percent)&&runtime.request(true),"custom scale queued through renderer");
        const auto queued=runtime.refresh_snapshot();dispatch(queued.requested!=queued.dispatched?6:0);
        params.values={{"Width",3440},{"Height",1440},{"OutWidth",2293},{"OutHeight",960}};
        get(&params,"OutWidth",&input_width);get(&params,"OutHeight",&input_height);
        require(input_width==render_scale::dimension(3440,percent)&&input_height==render_scale::dimension(1440,percent),"same percentage contract for DLSS and FSR input dimensions");
        require(input_width<=3440&&input_height<=1440&&input_width&&input_height,"custom dimensions bounded to native");
        params.values={{"Width",input_width},{"Height",input_height},{"OutWidth",3440},{"OutHeight",1440}};
        create_now();require(!runtime.refresh_snapshot().pending(),"custom creation acknowledges exact selected dimensions");
    }
    std::printf("DLAA host %s integration, custom render scales, apply, K, foreign-feature and error-preservation tests passed\n", scenario.c_str());
}
