#pragma once
#include "render_scale.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

// This component contains the typed hook behavior, not an installer. The host
// owns code-page protection, thread suspension, trampolines and module lifetime.
// See DLAA-RESEARCH.md. These RVAs support tll.exe 1.4.21058.0 only.
namespace dlaa_runtime
{
using Result = std::uint32_t;
using GetUI = Result (*)(void *, const char *, unsigned int *);
using SetUI = void (*)(void *, const char *, unsigned int);
using CreateFeature = Result (*)(void *, std::uint32_t, void *, void **);
static_assert(sizeof(unsigned int) == 4);

inline constexpr Result success = 1;
inline constexpr std::uint32_t super_sampling = 1;
inline constexpr unsigned int preset_k = 11;
inline constexpr std::uintptr_t get_ui_rva = 0x22178A0;
inline constexpr std::uintptr_t set_ui_rva = 0x2217B80;
inline constexpr std::uintptr_t create_feature_rva = 0x2218490;
inline constexpr std::uintptr_t parameters_rva = 0x383DDA8;
inline constexpr std::uintptr_t feature_handle_rva = 0x383DDA0;
inline constexpr std::uintptr_t upscale_mode_rva = 0x3FE0370;
inline constexpr std::uintptr_t dlss_quality_rva = 0x3FE0358;
inline constexpr std::uintptr_t input_dimensions_rva = 0x3FE0374;
inline constexpr std::uintptr_t output_dimensions_rva = 0x66E7050;

struct Layout
{
    std::uintptr_t get_ui, set_ui, create_feature, parameters, feature_handle;
    std::uintptr_t upscale_mode, dlss_quality, input_dimensions, output_dimensions;
    std::uintptr_t guard_parameters, guard_create_1, guard_create_2;
    std::uintptr_t refresh_sequence, refresh_hook, refresh_call, refresh_test, refresh_range_end;
    std::array<std::uint8_t,7> create_parameter_load;
    std::array<std::uint8_t,7> guard_parameter_load;
    std::array<std::uint8_t,5> guard_create_call_1;
    std::array<std::uint8_t,5> guard_create_call_2;
    std::array<std::uint8_t,28> refresh_sequence_bytes;
    std::array<std::uint8_t,14> refresh_hook_bytes;
    std::array<std::uint8_t,5> refresh_call_bytes;
};

inline constexpr Layout lost_legacy_layout = {
    get_ui_rva,set_ui_rva,create_feature_rva,parameters_rva,feature_handle_rva,
    upscale_mode_rva,dlss_quality_rva,input_dimensions_rva,output_dimensions_rva,
    0x16CA7B0,0x16CAB0A,0x16CB744,0x160AE39,0x160AE5F,0x160B16F,0x160B1F9,0x160B21E,
    {0x48,0x8B,0x1D,0x47,0xB7,0x57,0x01},
    {0x48,0x8B,0x35,0xF1,0x35,0x17,0x02},
    {0xE8,0x81,0xD9,0xB4,0x00},{0xE8,0x47,0xCD,0xB4,0x00},
    {0x41,0x83,0xFA,0x07,0x75,0x4C,0x8B,0x87,0x14,0x15,0x01,0x00,
     0x83,0xFD,0x07,0x41,0xBA,0x06,0x00,0x00,0x00,0x41,0x8B,0xCA,0x41,0x0F,0x44,0xCD},
    {0x44,0x39,0x83,0x10,0x15,0x01,0x00,0x41,0x0F,0x45,0xCA,0x45,0x3B,0xCF},
    {0xE8,0xAC,0xF4,0x0B,0x00}
};

inline constexpr Layout uncharted4_layout = {
    // These are the parameter object and feature HANDLE slots used by the
    // call sites, not the NGX export function-pointer table at 0x35F80xx.
    0x20D7680,0x20D7960,0x20D8270,0x36A2140,0x3653AD8,
    0x3E35580,0x3E35568,0x3E35584,0x6532F10,
    0x15DECE0,0x15DF03A,0x15DFC74,0x151FCD9,0x151FCFF,0x152000F,0x1520099,0x15200BE,
    {0x48,0x8B,0x1D,0x17,0xFE,0x51,0x01},
    {0x48,0x8B,0x35,0x59,0x34,0x0C,0x02},
    {0xE8,0x31,0x92,0xAF,0x00},{0xE8,0xF7,0x85,0xAF,0x00},
    {0x41,0x83,0xFA,0x07,0x75,0x4C,0x8B,0x87,0xB4,0x14,0x01,0x00,
     0x83,0xFD,0x07,0x41,0xBA,0x06,0x00,0x00,0x00,0x41,0x8B,0xCA,0x41,0x0F,0x44,0xCD},
    {0x44,0x39,0x83,0xB0,0x14,0x01,0x00,0x41,0x0F,0x45,0xCA,0x45,0x3B,0xCF},
    {0xE8,0x3C,0xEB,0x0B,0x00}
};

// Exactly three complete, position-independent instructions in each prologue.
// A host can copy these 15 bytes, append its absolute jump to entry+15, and
// replace the entry with a 14-byte absolute jump plus one NOP.
inline constexpr std::array<std::uint8_t, 15> get_ui_prologue = {
    0x48,0x89,0x5C,0x24,0x08, 0x48,0x89,0x74,0x24,0x10, 0x48,0x89,0x7C,0x24,0x18};
inline constexpr std::array<std::uint8_t, 15> create_feature_prologue = {
    0x48,0x89,0x5C,0x24,0x08, 0x48,0x89,0x6C,0x24,0x10, 0x48,0x89,0x74,0x24,0x18};

inline constexpr std::array<const char *, 6> preset_names = {
    "DLSS.Hint.Render.Preset.DLAA", "DLSS.Hint.Render.Preset.Quality",
    "DLSS.Hint.Render.Preset.Balanced", "DLSS.Hint.Render.Preset.Performance",
    "DLSS.Hint.Render.Preset.UltraPerformance", "DLSS.Hint.Render.Preset.UltraQuality"};

template <typename Reader, typename T>
bool read(Reader &reader, std::uintptr_t base, std::uintptr_t offset, T &value)
{
    return base >= 0x10000 && offset <= std::numeric_limits<std::uintptr_t>::max() - base &&
        reader(base + offset, &value, sizeof(value));
}

template <typename Reader, std::size_t N>
bool matches(Reader &reader, std::uintptr_t base, std::uintptr_t offset,
             const std::array<std::uint8_t, N> &expected)
{
    std::array<std::uint8_t, N> actual{};
    return read(reader, base, offset, actual) && actual == expected;
}

template <typename Reader>
bool supported_layout(std::uintptr_t base, const Layout &layout, Reader &&reader)
{
    // Check wrapper identity beyond its common prologue, the parameter singleton
    // load and the two creation call sites. The host must also check tll.exe's
    // exact build and that all RVAs lie in the expected PE sections.
    return matches(reader, base, layout.get_ui, get_ui_prologue) &&
        matches(reader, base, layout.get_ui + 0x21,
            std::array<std::uint8_t, 4>{0x48,0x8B,0x58,0x60}) &&
        matches(reader, base, layout.create_feature, create_feature_prologue) &&
        matches(reader, base, layout.create_feature + 0x1A, layout.create_parameter_load) &&
        matches(reader, base, layout.set_ui, get_ui_prologue) &&
        matches(reader, base, layout.set_ui + 0x21,
            std::array<std::uint8_t, 4>{0x48,0x8B,0x58,0x20}) &&
        matches(reader, base, layout.guard_parameters, layout.guard_parameter_load) &&
        matches(reader, base, layout.guard_create_1, layout.guard_create_call_1) &&
        matches(reader, base, layout.guard_create_2, layout.guard_create_call_2);
}

template <typename Reader>
bool supported_layout(std::uintptr_t base, Reader &&reader)
{
    return supported_layout(base, lost_legacy_layout, std::forward<Reader>(reader));
}

// Keep one Query per calling thread. Each native optimal-settings result begins
// with OutWidth, followed by OutHeight and dynamic bounds. Latching the request
// here prevents a UI click between the two dimensions from making a mixed size.
struct Query
{
    void *parameters = nullptr;
    unsigned int width = 0;
    unsigned int height = 0;
    bool native = false;
};

inline bool named(const char *actual, const char *expected)
{
    return actual && std::strcmp(actual, expected) == 0;
}

inline bool valid_dimension(unsigned int value)
{
    return value > 0 && value <= 16384; // D3D12 2D texture dimension limit.
}

template <typename Original>
Result get_ui(Query &query, bool request_native, void *expected_parameters,
              Original &&original, void *parameters, const char *name, unsigned int *output,int render_percent=100)
{
    const auto result = original(parameters, name, output);
    if (named(name, "OutWidth"))
    {
        query = {};
        if (result == success && output && *output && request_native &&
            parameters && parameters == expected_parameters)
        {
            unsigned int width = 0, height = 0;
            // The unhooked trampoline is essential: do not recursively invoke
            // the patched wrapper or synthesize successful NGX results.
            if (original(parameters, "Width", &width) == success &&
                original(parameters, "Height", &height) == success &&
                valid_dimension(width) && valid_dimension(height))
                query = {parameters, render_scale::dimension(width,render_percent),render_scale::dimension(height,render_percent), true};
        }
    }
    if (result != success || !output || !*output || !query.native ||
        !parameters || parameters != expected_parameters || parameters != query.parameters)
        return result;

    if (named(name, "OutWidth") || named(name, "DLSS.Get.Dynamic.Max.Render.Width") ||
        named(name, "DLSS.Get.Dynamic.Min.Render.Width"))
        *output = query.width;
    else if (named(name, "OutHeight") || named(name, "DLSS.Get.Dynamic.Max.Render.Height") ||
             named(name, "DLSS.Get.Dynamic.Min.Render.Height"))
        *output = query.height;
    return result;
}

struct CreationReport
{
    std::uint32_t input_width = 0, input_height = 0;
    std::uint32_t output_width = 0, output_height = 0;
    std::uint32_t preset_readback_mask = 0;
    Result result = 0;
    bool observed = false;
    bool handle_created = false;

    bool native_resolution_created() const
    {
        return observed && result == success && handle_created &&
            valid_dimension(input_width) && valid_dimension(input_height) &&
            input_width == output_width && input_height == output_height;
    }
};

// Called only in the native CreateFeature hook, immediately before forwarding
// the game's existing creation. No worker-thread engine call is involved.
// K is unconditional for this user's DLSS and DLAA; it is not tied to F7 or
// whether DLAA was requested. This does not change any global driver setting.
template <typename OriginalCreate, typename OriginalGet, typename NativeSet>
Result create_feature(CreationReport &report, void *expected_parameters,
                      OriginalCreate &&original, OriginalGet &&get, NativeSet &&set,
                      void *command_list, std::uint32_t feature, void *parameters, void **handle)
{
    const bool ours = parameters && parameters == expected_parameters && feature == super_sampling;
    if (!ours)
        return original(command_list, feature, parameters, handle);
    report = {};
    if (ours)
    {
        report.observed = true;
        for (const auto *key : preset_names)
            set(parameters, key, preset_k);
        for (std::size_t index = 0; index < preset_names.size(); ++index)
        {
            unsigned int value = 0;
            if (get(parameters, preset_names[index], &value) == success && value == preset_k)
                report.preset_readback_mask |= 1U << index;
        }
        const auto dimension = [&](const char *key, unsigned int &value)
        {
            if (get(parameters, key, &value) != success)
                value = 0;
        };
        // At creation Width/Height mean INPUT, OutWidth/OutHeight mean OUTPUT.
        // At optimal query Width/Height instead describe the target. Do not use
        // cached optimal-query dimensions as proof of the creation contract.
        dimension("Width", report.input_width);
        dimension("Height", report.input_height);
        dimension("OutWidth", report.output_width);
        dimension("OutHeight", report.output_height);
    }
    const auto result = original(command_list, feature, parameters, handle);
    if (ours)
    {
        report.result = result;
        report.handle_created = result == success && handle && *handle;
    }
    return result;
}

// Every published field is atomic. A single short writer lock also allows
// concurrent NGX creation hooks without mixing their reports. Readers never
// spin or touch a non-atomic object while another thread modifies it.
class PublishedCreation
{
public:
    void publish(const CreationReport &report)
    {
        while (writer_.test_and_set(std::memory_order_acquire)) {}
        sequence_.fetch_add(1);
        input_.store(pack(report.input_width, report.input_height));
        output_.store(pack(report.output_width, report.output_height));
        mask_.store(report.preset_readback_mask);
        result_.store(report.result);
        flags_.store((report.observed ? 1U : 0U) | (report.handle_created ? 2U : 0U));
        sequence_.fetch_add(1);
        writer_.clear(std::memory_order_release);
    }

    bool snapshot(CreationReport &report) const
    {
        const auto before = sequence_.load();
        if (before & 1U) return false;
        const auto input = input_.load(), output = output_.load();
        const auto mask = mask_.load(), result = result_.load(), flags = flags_.load();
        if (before != sequence_.load()) return false;
        report = {static_cast<std::uint32_t>(input), static_cast<std::uint32_t>(input >> 32),
                  static_cast<std::uint32_t>(output), static_cast<std::uint32_t>(output >> 32),
                  mask, result, (flags & 1U) != 0, (flags & 2U) != 0};
        return true;
    }

private:
    static std::uint64_t pack(std::uint32_t width, std::uint32_t height)
    {
        return width | (static_cast<std::uint64_t>(height) << 32);
    }
    std::atomic_flag writer_ = ATOMIC_FLAG_INIT;
    std::atomic<std::uint64_t> sequence_ = 0, input_ = 0, output_ = 0;
    std::atomic<std::uint32_t> mask_ = 0, result_ = 0, flags_ = 0;
};
} // namespace dlaa_runtime
