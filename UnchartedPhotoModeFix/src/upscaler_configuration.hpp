#pragma once

#include "upscaler_policy.hpp"
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <string>

namespace upscaler_configuration
{
class Runtime
{
public:
    void configure(std::filesystem::path addon_directory, std::filesystem::path settings_path)
    {
        addon_directory_ = std::move(addon_directory);
        settings_path_ = std::move(settings_path);
        const auto value = std::clamp(GetPrivateProfileIntW(L"ImageQuality", L"UpscalerMode", 0,
            settings_path_.c_str()), 0U, 3U);
        requested_.store(static_cast<upscaler_policy::Selection>(value));
        const auto saved = std::clamp(GetPrivateProfileIntW(L"UpscalerDetection", L"EffectiveMode", 0,
            settings_path_.c_str()), 0U, 3U);
        detected_.store(static_cast<upscaler_policy::Selection>(saved));
        detection_complete_.store(GetPrivateProfileIntW(L"UpscalerDetection", L"Completed", 0,
            settings_path_.c_str()) != 0);
    }

    void observe_device(std::uint32_t vendor_id)
    {
        const auto candidate = upscaler_policy::detect(vendor_id);
        if (candidate == upscaler_policy::Selection::automatic || attempted_.exchange(true)) return;
        if (requested() == upscaler_policy::Selection::automatic)
        {
            // Automatic detection is intentionally a first-launch operation.
            // Once committed, subsequent launches reuse the recorded choice;
            // choosing Automatic in the UI explicitly arms a fresh detection.
            if (!detection_complete_.load() || detected() == upscaler_policy::Selection::automatic)
            {
                detected_.store(candidate);
                wchar_t number[16] = {};
                _snwprintf_s(number, _countof(number), _TRUNCATE, L"%u", vendor_id);
                const bool saved = WritePrivateProfileStringW(L"UpscalerDetection", L"VendorId", number,
                    settings_path_.c_str()) != FALSE && persist_detected(candidate) &&
                    WritePrivateProfileStringW(L"UpscalerDetection", L"Completed", L"1", settings_path_.c_str()) != FALSE;
                detection_complete_.store(saved);
                save_failed_.store(!saved);
            }
        }
        if (!apply(effective())) save_failed_.store(true);
    }

    bool select(upscaler_policy::Selection selection)
    {
        requested_.store(selection);
        wchar_t number[8] = {};
        _snwprintf_s(number, _countof(number), _TRUNCATE, L"%d", static_cast<int>(selection));
        bool saved = WritePrivateProfileStringW(L"ImageQuality", L"UpscalerMode", number,
            settings_path_.c_str()) != FALSE;
        if (selection == upscaler_policy::Selection::automatic)
        {
            detected_.store(upscaler_policy::Selection::automatic);
            detection_complete_.store(false);
            saved = persist_detected(upscaler_policy::Selection::automatic) && saved;
            saved = WritePrivateProfileStringW(L"UpscalerDetection", L"Completed", L"0",
                settings_path_.c_str()) != FALSE && saved;
        }
        else
        {
            detected_.store(selection);
            saved = persist_detected(selection) && saved;
        }
        const auto selected = effective();
        if (selected != upscaler_policy::Selection::automatic)
            saved = apply(selected) && saved;
        restart_required_.store(true);
        save_failed_.store(!saved);
        return saved;
    }

    upscaler_policy::Selection requested() const { return requested_.load(); }
    upscaler_policy::Selection detected() const { return detected_.load(); }
    upscaler_policy::Selection effective() const
    {
        return upscaler_policy::effective(requested(), detected());
    }
    bool restart_required() const { return restart_required_.load(); }
    bool save_failed() const { return save_failed_.load(); }

private:
    bool persist_detected(upscaler_policy::Selection value)
    {
        wchar_t number[8] = {};
        _snwprintf_s(number, _countof(number), _TRUNCATE, L"%d", static_cast<int>(value));
        return WritePrivateProfileStringW(L"UpscalerDetection", L"EffectiveMode", number,
            settings_path_.c_str()) != FALSE;
    }

    bool write(const wchar_t *section, const wchar_t *key, const wchar_t *value)
    {
        const auto path = addon_directory_ / L"OptiScaler.ini";
        wchar_t current[128] = {};
        GetPrivateProfileStringW(section, key, L"", current, _countof(current), path.c_str());
        if (std::wcscmp(current, value) == 0) return true;
        if (!WritePrivateProfileStringW(section, key, value, path.c_str())) return false;
        // Device detection runs after the bridge can already have loaded its
        // settings. Report changes on first detection as well as manual edits.
        restart_required_.store(true);
        return true;
    }

    bool apply(upscaler_policy::Selection selection)
    {
        bool result = true;
        // Selected input dimensions are enforced by the guarded NGX hooks. This
        // file chooses only the implementation that consumes those inputs.
        if (selection == upscaler_policy::Selection::nvidia_dlaa)
        {
            result = write(L"Upscalers", L"Dx12Upscaler", L"dlss") && result;
            result = write(L"DLSS", L"Enabled", L"true") && result;
            result = write(L"DLSS", L"RenderPresetOverride", L"true") && result;
            result = write(L"DLSS", L"RenderPresetForAll", L"11") && result;
            result = write(L"Spoofing", L"Dxgi", L"false") && result;
        }
        else if (selection == upscaler_policy::Selection::amd_fsr_native ||
                 selection == upscaler_policy::Selection::amd_fsr31_native)
        {
            result = write(L"Upscalers", L"Dx12Upscaler", L"fsr31") && result;
            // The native 0.9.4 backend selector is independent of the DLL
            // upgrade switch. Auto can still pick bundled FSR4 on RDNA4.
            result = write(L"FSR", L"UpscalerIndex",
                selection == upscaler_policy::Selection::amd_fsr31_native ? L"1" : L"auto") && result;
            result = write(L"FSR", L"Fsr4Update",
                selection == upscaler_policy::Selection::amd_fsr31_native ? L"false" : L"auto") && result;
            result = write(L"FSR", L"Fsr4Preset", L"0") && result;
            result = write(L"Spoofing", L"Dxgi", L"true") && result;
        }
        return result;
    }

    std::filesystem::path addon_directory_, settings_path_;
    std::atomic<upscaler_policy::Selection> requested_{upscaler_policy::Selection::automatic};
    std::atomic<upscaler_policy::Selection> detected_{upscaler_policy::Selection::automatic};
    std::atomic<bool> attempted_{false}, detection_complete_{false}, restart_required_{false}, save_failed_{false};
};
} // namespace upscaler_configuration
