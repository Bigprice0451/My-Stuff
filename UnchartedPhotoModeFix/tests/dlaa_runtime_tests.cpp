#include "../src/dlaa_runtime.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <unordered_map>

namespace dl = dlaa_runtime;
void check(bool condition, const char *message)
{
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}

struct Parameters
{
    std::unordered_map<std::string, unsigned int> values = {
        {"Width", 3440}, {"Height", 1440}, {"OutWidth", 2293}, {"OutHeight", 960},
        {"DLSS.Get.Dynamic.Max.Render.Width", 3000}, {"DLSS.Get.Dynamic.Max.Render.Height", 1200},
        {"DLSS.Get.Dynamic.Min.Render.Width", 1000}, {"DLSS.Get.Dynamic.Min.Render.Height", 500}};
    int get_count = 0, set_count = 0;
    static dl::Result get(void *opaque, const char *name, unsigned int *output)
    {
        if (!opaque || !name || !output) return 0xBAD00005;
        auto &self = *static_cast<Parameters *>(opaque);
        ++self.get_count;
        const auto found = self.values.find(name);
        if (found == self.values.end()) return 0xBAD00010;
        *output = found->second;
        return dl::success;
    }
    static void set(void *opaque, const char *name, unsigned int value)
    {
        auto &self = *static_cast<Parameters *>(opaque);
        ++self.set_count;
        self.values[name] = value;
    }
};

int main()
{
    Parameters params, other;
    dl::Query query;
    unsigned int value = 0;
    const auto read_query = [&](const char *name, bool requested = true, void *actual = nullptr)
    {
        return dl::get_ui(query, requested, &params, Parameters::get,
                          actual ? actual : &params, name, &value);
    };
    check(read_query("OutWidth") == dl::success && value == 3440, "native width");
    check(read_query("OutHeight", false) == dl::success && value == 1440, "latch across UI toggle");
    for (const auto *name : {"DLSS.Get.Dynamic.Min.Render.Width", "DLSS.Get.Dynamic.Max.Render.Width"})
        check(read_query(name) == dl::success && value == 3440, "native width bounds");
    for (const auto *name : {"DLSS.Get.Dynamic.Min.Render.Height", "DLSS.Get.Dynamic.Max.Render.Height"})
        check(read_query(name) == dl::success && value == 1440, "native height bounds");
    check(read_query("Width") == dl::success && value == 3440, "ordinary property passes through");
    check(read_query("OutWidth", false) == dl::success && value == 2293, "disabled next query");
    check(read_query("OutHeight") == dl::success && value == 960, "disabled query remains paired");
    check(read_query("OutWidth", true, &other) == dl::success && value == 2293, "foreign params untouched");
    check(read_query("OutHeight") == dl::success && value == 960, "foreign width clears old query");
    params.values["Width"] = 0;
    check(read_query("OutWidth") == dl::success && value == 2293, "zero target rejected");
    params.values["Width"] = 16385;
    check(read_query("OutWidth") == dl::success && value == 2293, "oversized target rejected");
    params.values["Width"] = 3840;
    params.values["Height"] = 2160;
    check(read_query("OutWidth") == dl::success && value == 3840, "resolution change width");
    check(read_query("OutHeight") == dl::success && value == 2160, "resolution change height");
    params.values.erase("Height");
    check(read_query("OutWidth") == dl::success && value == 2293, "failed dimension read passes through");
    params.values["Height"] = 2160;
    params.values["OutWidth"] = 0;
    check(read_query("OutWidth") == dl::success && value == 0, "NGX zero stays zero");
    check(read_query("Absent") == 0xBAD00010, "NGX failure preserved");
    check(dl::get_ui(query, true, &params, Parameters::get, &params, "OutWidth", nullptr) == 0xBAD00005,
          "null output forwarded");

    params.values["OutWidth"] = 3840;
    params.values["OutHeight"] = 2160;
    dl::CreationReport report;
    void *handle = nullptr;
    int creates = 0;
    const auto create = [&](void *command, std::uint32_t feature, void *opaque, void **out)
    {
        ++creates;
        check(command == &creates && feature == 1 && opaque == &params, "creation ABI forwarded");
        for (const auto *key : dl::preset_names)
            check(params.values[key] == dl::preset_k, "K written before native creation");
        *out = &query;
        return dl::success;
    };
    check(dl::create_feature(report, &params, create, Parameters::get, Parameters::set,
        &creates, 1, &params, &handle) == dl::success, "creation result forwarded");
    check(creates == 1 && params.set_count == 6, "one creation and six hints");
    check(report.preset_readback_mask == 63 && report.native_resolution_created(), "creation contract proof");
    params.values["Width"] = 2560;
    dl::create_feature(report, &params, create, Parameters::get, Parameters::set,
        &creates, 1, &params, &handle);
    check(!report.native_resolution_created() && report.preset_readback_mask == 63,
          "K applies to upscaling too; it is not proof of native dimensions");
    const auto fail = [](void *, std::uint32_t, void *, void **) { return dl::Result{0xBAD00005}; };
    dl::create_feature(report, &params, fail, Parameters::get, Parameters::set,
        &creates, 1, &params, &handle);
    check(!report.handle_created && report.result == 0xBAD00005, "stale handle not successful creation");
    const auto previous_sets = params.set_count;
    dl::create_feature(report, &other, fail, Parameters::get, Parameters::set,
        &creates, 1, &params, &handle);
    check(report.observed && report.result == 0xBAD00005 && params.set_count == previous_sets,
          "foreign creation leaves current report untouched");
    dl::create_feature(report, &params, fail, Parameters::get, Parameters::set,
        &creates, 2, &params, &handle);
    check(report.observed && report.result == 0xBAD00005 && params.set_count == previous_sets,
          "other feature leaves current report untouched");

    dl::PublishedCreation published;
    std::atomic<bool> done = false;
    std::thread writer([&]
    {
        for (std::uint32_t index = 1; index < 30000; ++index)
            published.publish({index, index, index, index, 63, 1, true, true});
        done = true;
    });
    while (!done.load())
    {
        if (published.snapshot(report))
            check(report.input_width == report.input_height && report.input_width == report.output_width &&
                report.input_width == report.output_height, "atomic snapshot contains one whole report");
    }
    writer.join();
    check(published.snapshot(report) && report.input_width == 29999, "final report published");
    check(!dl::supported_layout(0, [](auto, auto, auto) { return true; }), "invalid image base rejected");
    std::cout << "DLAA dimension, preset, failure, ABI and concurrent-report tests passed\n";
}
