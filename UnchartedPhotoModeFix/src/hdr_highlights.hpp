#pragma once
#include <Windows.h>
#include <dxgi1_6.h>
#include <reshade_api.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <cstdint>
#include <string>
#include "hdr_capture_diagnostic.hpp"

namespace hdr_highlights
{
// All access is on ReShade's render/overlay thread. No game hooks, retained COM
// pointers, or display setting changes. Handles are reacquired after reloads.
class Controls
{
public:
    void load(const wchar_t *path)
    {
        path_ = path;
        capture_.initialize(path);
        enabled_ = GetPrivateProfileIntW(L"HDRHighlights", L"Enabled", 1, path) != 0;
        automatic_ = GetPrivateProfileIntW(L"HDRHighlights", L"UseDisplayPeak", 1, path) != 0;
        manual_peak_ = read(L"PeakNits", 1000.f, 250.f, 4000.f);
        knee_ = read(L"KneePercent", 60.f, 30.f, 90.f);
    }

    void update(reshade::api::effect_runtime *runtime, reshade::api::color_space colour)
    {
        technique_ready_ = false;
        effects_enabled_ = runtime->get_effects_state();
        hdr_ = colour == reshade::api::color_space::hdr10_pq || colour == reshade::api::color_space::scrgb;
        // Do not use find_technique/find_uniform_variable here. MSVC ReShade
        // and this MinGW add-on disagree on virtual aggregate return values;
        // even the eight-byte handle needs a hidden output pointer in ReShade.
        // Void-return enumeration and caller-owned name buffers avoid that ABI
        // boundary. See HDR-HIGHLIGHTS.md for the launch-crash evidence.
        reshade::api::effect_technique technique{};
        runtime->enumerate_techniques("ChloeHDR.fx",
            [](reshade::api::effect_runtime *owner, reshade::api::effect_technique candidate, void *data) {
                char name[64]{};
                size_t length = sizeof(name);
                owner->get_technique_name(candidate, name, &length);
                name[sizeof(name) - 1] = '\0';
                if (std::strcmp(name, "ChloeHDRHighlights") == 0)
                    *static_cast<reshade::api::effect_technique *>(data) = candidate;
            }, &technique);
        if (!technique.handle) return; // absent/compiling; never claim active
        // Retain only its numeric identity for comparisons, never a dereferenceable
        // handle. Reload completion also invalidates this state even if the
        // allocator happens to reuse the old technique address.
        if (technique_identity_ != technique.handle)
        {
            technique_identity_ = technique.handle;
            dirty_ = true;
            last_rendered_ = 0;
        }
        const auto now = GetTickCount64();
        if (automatic_ && hdr_ && now >= next_display_query_)
            query_display(runtime, now);
        const float peak = automatic_ && display_peak_ > 0.f ? display_peak_ : manual_peak_;
        const float fraction = knee_ * .01f;
        const int encoding = colour == reshade::api::color_space::hdr10_pq ? 3 :
                             colour == reshade::api::color_space::scrgb ? 2 : 0;
        const bool refresh = dirty_ || peak != applied_peak_ || fraction != applied_fraction_ ||
                             encoding != applied_encoding_ || now >= next_uniform_check_;
        if (refresh)
        {
            struct Uniforms
            {
                reshade::api::effect_uniform_variable peak{}, knee{}, encoding{}, signal{};
            } uniforms;
            runtime->enumerate_uniform_variables("ChloeHDR.fx",
                [](reshade::api::effect_runtime *owner, reshade::api::effect_uniform_variable candidate, void *data) {
                    char name[64]{};
                    size_t length = sizeof(name);
                    owner->get_uniform_variable_name(candidate, name, &length);
                    name[sizeof(name) - 1] = '\0';
                    auto &found = *static_cast<Uniforms *>(data);
                    if (std::strcmp(name, "PeakNits") == 0) found.peak = candidate;
                    else if (std::strcmp(name, "KneeFraction") == 0) found.knee = candidate;
                    else if (std::strcmp(name, "OutputEncoding") == 0) found.encoding = candidate;
                    else if (std::strcmp(name, "KneeSignal") == 0) found.signal = candidate;
                }, &uniforms);
            const bool complete = uniforms.peak.handle && uniforms.knee.handle && uniforms.encoding.handle && uniforms.signal.handle;
            values_ready_ = false;
            if (complete)
            {
                const float signal=encoded_knee(peak*fraction,encoding);
                runtime->set_uniform_value_float(uniforms.signal, &signal, 1);
                runtime->set_uniform_value_float(uniforms.peak, &peak, 1);
                runtime->set_uniform_value_float(uniforms.knee, &fraction, 1);
                runtime->set_uniform_value_int(uniforms.encoding, &encoding, 1);
                float actual_peak = 0.f, actual_fraction = 0.f, actual_signal = 0.f; int actual_encoding = -1;
                runtime->get_uniform_value_float(uniforms.peak, &actual_peak, 1);
                runtime->get_uniform_value_float(uniforms.knee, &actual_fraction, 1);
                runtime->get_uniform_value_int(uniforms.encoding, &actual_encoding, 1);
                runtime->get_uniform_value_float(uniforms.signal, &actual_signal, 1);
                values_ready_ = actual_signal==signal && std::abs(actual_peak-peak) < .01f &&
                    std::abs(actual_fraction-fraction) < .0001f && actual_encoding == encoding;
            }
            applied_peak_ = peak; applied_fraction_ = fraction; applied_encoding_ = encoding;
            dirty_ = false;
            next_uniform_check_ = now + 1000;
        }
        const bool selected = enabled_ && hdr_ && values_ready_;
        if (runtime->get_technique_state(technique) != selected)
            runtime->set_technique_state(technique, selected);
        technique_ready_ = values_ready_ && runtime->get_technique_state(technique);
        capture_.poll(*runtime,colour,peak,fraction,encoding,selected,
            last_rendered_&&now-last_rendered_<1500);
    }

    // Called after an actual technique draw. A matching handle is compared only;
    // no stale runtime handle is used for an API call.
    void rendered(reshade::api::effect_technique technique)
    {
        if (technique.handle && technique.handle == technique_identity_)
            last_rendered_ = GetTickCount64();
    }
    void effects_reloaded()
    {
        technique_identity_ = 0; dirty_ = true; values_ready_ = false;
        technique_ready_ = false; last_rendered_ = 0; next_uniform_check_ = 0;
    }

    void draw()
    {
        ImGui::TextUnformatted("HDR highlights");
        bool changed = ImGui::Checkbox("Protect bright HDR detail", &enabled_);
        if (enabled_)
        {
            changed = ImGui::Checkbox("Use display-reported peak brightness", &automatic_) || changed;
            if (!automatic_ || display_peak_ <= 0.f)
                changed = ImGui::SliderFloat("Peak brightness", &manual_peak_, 250.f, 4000.f, "%.0f nits") || changed;
            else
                ImGui::Text("Display peak: %.0f nits", display_peak_);
            changed = ImGui::SliderFloat("Highlight compression starts", &knee_, 30.f, 90.f, "%.0f%% of peak") || changed;
            ImGui::TextWrapped("Lower this percentage for a softer transition in bright skies and sunlit surfaces. Shadows and midtones below it remain unchanged.");
            if (automatic_ && display_peak_ <= 0.f)
                ImGui::TextWrapped("Display brightness is unavailable; the Peak brightness value above is used.");
        }
        if (ImGui::Button("Reset HDR highlight settings"))
        {
            enabled_ = automatic_ = true; manual_peak_ = 1000.f; knee_ = 60.f; changed = true;
        }
        if (changed) { dirty_ = true; save_failed_ = !save(); }
        if (save_failed_)
        {
            ImGui::TextWrapped("HDR changes apply this session, but could not be saved.");
            if (ImGui::Button("Retry saving HDR settings")) save_failed_ = !save();
        }
        if (!hdr_) ImGui::TextWrapped("HDR protection is inactive outside HDR output.");
        else if (!enabled_) ImGui::TextUnformatted("HDR highlight protection off.");
        else if (!technique_ready_) ImGui::TextWrapped("HDR effect is unavailable or loading. Check ChloeHDR.fx in the ReShade Home tab.");
        else if (enabled_ && !effects_enabled_) ImGui::TextWrapped("ReShade effects are disabled. Enable effects in ReShade to apply HDR protection.");
        else if (!last_rendered_ || GetTickCount64()-last_rendered_ > 1500)
            ImGui::TextWrapped("HDR effect is enabled but has not rendered yet. Check the ReShade effect status.");
        else ImGui::TextUnformatted("HDR highlight protection active. Settings save automatically.");
        ImGui::Separator();
    }

    void reset_runtime()
    {
        effects_reloaded();
        technique_ready_ = hdr_ = effects_enabled_ = false; display_peak_ = 0.f; next_display_query_ = 0;
    }

private:
    std::wstring path_;
    bool enabled_ = true, automatic_ = true, hdr_ = false, technique_ready_ = false, save_failed_ = false;
    bool effects_enabled_ = false, dirty_ = true, values_ready_ = false;
    std::uint64_t technique_identity_ = 0;
    ULONGLONG last_rendered_ = 0, next_uniform_check_ = 0;
    float applied_peak_ = 0.f, applied_fraction_ = 0.f;
    int applied_encoding_ = -1;
    float manual_peak_ = 1000.f, display_peak_ = 0.f, knee_ = 60.f;
    ULONGLONG next_display_query_ = 0;
    CaptureDiagnostic capture_;

    static float encoded_knee(float nits,int encoding)
    {
        if(encoding==2)return nits/80.f;
        if(encoding!=3)return 0.f;
        const double p=std::pow(double(nits)/10000.,.1593017578125);
        // Slightly conservative threshold leaves the knee boundary to the
        // original decoder and shoulder, avoiding float-rounding ambiguity.
        return float(std::pow((.8359375+18.8515625*p)/(1.+18.6875*p),78.84375))-.00001f;
    }

    void query_display(reshade::api::effect_runtime *runtime, ULONGLONG now)
    {
        next_display_query_ = now + 1000;
        display_peak_ = 0.f;
        auto *swapchain = reinterpret_cast<IDXGISwapChain *>(runtime->get_native());
        IDXGIOutput *output = nullptr;
        if (swapchain && SUCCEEDED(swapchain->GetContainingOutput(&output)))
        {
            IDXGIOutput6 *output6 = nullptr;
            if (SUCCEEDED(output->QueryInterface(IID_PPV_ARGS(&output6))))
            {
                DXGI_OUTPUT_DESC1 description{};
                if (SUCCEEDED(output6->GetDesc1(&description)) && std::isfinite(description.MaxLuminance) &&
                    description.MaxLuminance >= 250.f && description.MaxLuminance <= 4000.f)
                    display_peak_ = description.MaxLuminance;
                output6->Release();
            }
            output->Release();
        }
    }

    float read(const wchar_t *key, float fallback, float minimum, float maximum)
    {
        wchar_t buffer[64]{}; wchar_t *end = nullptr;
        GetPrivateProfileStringW(L"HDRHighlights", key, L"", buffer, 64, path_.c_str());
        const float value = std::wcstof(buffer, &end);
        return end != buffer && *end == 0 && std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
    }
    bool save()
    {
        if (path_.empty()) return false;
        auto write = [&](const wchar_t *key, float value) {
            wchar_t text[32]{}; swprintf_s(text, 32, L"%.8g", value);
            return WritePrivateProfileStringW(L"HDRHighlights", key, text, path_.c_str()) != FALSE;
        };
        bool result = write(L"Enabled", enabled_ ? 1.f : 0.f);
        result = write(L"UseDisplayPeak", automatic_ ? 1.f : 0.f) && result;
        result = write(L"PeakNits", manual_peak_) && result;
        return write(L"KneePercent", knee_) && result;
    }
};
}
