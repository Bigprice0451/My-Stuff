#include "../src/upscaler_configuration.hpp"

#include <Windows.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
void require(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

std::wstring read(const std::filesystem::path &path, const wchar_t *section,
                  const wchar_t *key)
{
    wchar_t value[64] = {};
    GetPrivateProfileStringW(section, key, L"", value, static_cast<DWORD>(std::size(value)),
        path.c_str());
    return value;
}
}

int main()
{
    const auto root = std::filesystem::temp_directory_path() /
        (L"uncharted-upscaler-config-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::remove_all(root);
    std::filesystem::create_directory(root);
    const auto settings = root / L"UnchartedPhotoModeFix.ini";
    const auto optiscaler = root / L"OptiScaler.ini";
    try
    {
        upscaler_configuration::Runtime first;
        first.configure(root, settings);
        first.observe_device(0x10DE);
        require(first.effective() == upscaler_policy::Selection::nvidia_dlaa,
            "first NVIDIA render device selects DLAA");
        require(read(settings, L"UpscalerDetection", L"Completed") == L"1",
            "first detection is committed");
        require(read(optiscaler, L"Upscalers", L"Dx12Upscaler") == L"dlss",
            "NVIDIA selection writes the DLSS backend");
        require(read(optiscaler, L"DLSS", L"RenderPresetForAll") == L"11",
            "NVIDIA selection writes preset K");
        require(first.restart_required() && !first.save_failed(),
            "first bridge configuration change reports that a restart is required");
        const auto unchanged_time = std::filesystem::last_write_time(optiscaler);

        upscaler_configuration::Runtime saved;
        saved.configure(root, settings);
        saved.observe_device(0x1002);
        require(!saved.restart_required() && !saved.save_failed() &&
                std::filesystem::last_write_time(optiscaler) == unchanged_time,
            "unchanged saved backend performs no INI writes or restart prompt");
        require(saved.effective() == upscaler_policy::Selection::nvidia_dlaa,
            "completed automatic detection is not repeated");
        require(saved.select(upscaler_policy::Selection::amd_fsr_native),
            "manual AMD override is saved");
        require(read(optiscaler, L"Upscalers", L"Dx12Upscaler") == L"fsr31",
            "AMD override writes FSR 3.1");
        require(read(optiscaler, L"FSR", L"Fsr4Update") == L"auto" &&
                read(optiscaler, L"FSR", L"Fsr4Preset") == L"0",
            "AMD override enables automatic FSR4 Native AA");
        require(saved.select(upscaler_policy::Selection::amd_fsr31_native),
            "manual FSR 3.1 fallback is saved");
        require(read(optiscaler, L"Upscalers", L"Dx12Upscaler") == L"fsr31" &&
                read(optiscaler, L"FSR", L"Fsr4Update") == L"false" &&
                read(optiscaler, L"FSR", L"UpscalerIndex") == L"1",
            "FSR 3.1 fallback disables upgrade and selects the bundled FSR3 backend");

        upscaler_configuration::Runtime manual;
        manual.configure(root, settings);
        manual.observe_device(0x10DE);
        require(manual.effective() == upscaler_policy::Selection::amd_fsr31_native,
            "manual override takes precedence over detected hardware");
        require(manual.select(upscaler_policy::Selection::automatic),
            "automatic choice re-arms one-time detection");
        require(read(settings, L"UpscalerDetection", L"Completed") == L"0",
            "re-armed detection is persisted");

        upscaler_configuration::Runtime redetect;
        redetect.configure(root, settings);
        redetect.observe_device(0x1002);
        require(redetect.effective() == upscaler_policy::Selection::amd_fsr_native,
            "re-armed detection accepts the next AMD render device");
        require(read(optiscaler, L"FSR", L"UpscalerIndex") == L"auto",
            "automatic AMD mode removes the forced fallback backend");
        require(read(settings, L"UpscalerDetection", L"VendorId") == L"4098",
            "detected vendor ID is recorded");
        upscaler_configuration::Runtime blocked;
        blocked.configure(optiscaler, optiscaler / L"settings.ini");
        blocked.observe_device(0x10DE);
        require(blocked.save_failed(), "automatic configuration write failures are visible");
    }
    catch (...)
    {
        std::filesystem::remove_all(root);
        throw;
    }
    std::filesystem::remove_all(root);
    std::cout << "upscaler one-time detection and override tests passed\n";
}
