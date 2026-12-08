// Read-only diagnostic for the supported, already running Lost Legacy process.
// This uses the production header through an external ReadProcessMemory adapter.
#include "../src/cinematic_state.hpp"

#include <charconv>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>

namespace
{
bool number(std::string_view text, std::uint64_t &value, int radix = 10)
{
    if (radix == 16 && text.size() > 2 && text.substr(0, 2) == "0x")
        text.remove_prefix(2);
    if (text.empty())
        return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, radix);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

struct ProcessHandle
{
    HANDLE value = nullptr;
    ~ProcessHandle() { if (value) CloseHandle(value); }
};
}

int main(int argc, char **argv)
{
    std::uint64_t pid = 0, base = 0, samples = 1, interval_ms = 250;
    bool valid = argc >= 3 && number(argv[1], pid) && pid > 0 && pid <= MAXDWORD &&
        number(argv[2], base, 16) && base >= 0x10000 && base < 0x7FFFFFFFFFFF;
    for (int index = 3; valid && index < argc; index += 2)
    {
        if (index + 1 >= argc)
        {
            valid = false;
            break;
        }
        const std::string_view option = argv[index];
        if (option == "--samples")
            valid = number(argv[index + 1], samples) && samples >= 1 && samples <= 3600;
        else if (option == "--interval-ms")
            valid = number(argv[index + 1], interval_ms) && interval_ms >= 100 && interval_ms <= 10000;
        else
            valid = false;
    }
    if (!valid)
    {
        std::cerr << "Usage: cinematic_state_readcheck.exe PID HEX_BASE [--samples 1..3600] [--interval-ms 100..10000]\n";
        return 2;
    }

    ProcessHandle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, static_cast<DWORD>(pid))};
    if (!process.value)
    {
        std::cerr << "Cannot open process read-only; refresh the PID. Windows error " << GetLastError() << '\n';
        return 3;
    }
    wchar_t path[32768]{};
    DWORD length = 32768;
    if (!QueryFullProcessImageNameW(process.value, 0, path, &length) ||
        std::wstring(path) != L"Z:\\SteamLibrary\\steamapps\\common\\Uncharted Legacy of Thieves Collection\\tll.exe")
    {
        std::cerr << "Unexpected process path; no reads performed.\n";
        return 4;
    }
    const auto reader = [&process](std::uintptr_t address, void *destination, std::size_t size)
    {
        SIZE_T copied = 0;
        return ReadProcessMemory(process.value, reinterpret_cast<const void *>(address), destination,
                                 size, &copied) && copied == size;
    };
    if (!cinematic_state::detail::supported(reader, base))
    {
        std::cerr << "Unsupported executable signatures or stale base address.\n";
        return 5;
    }

    bool observed_known = false;
    for (std::uint64_t index = 0; index < samples; ++index)
    {
        DWORD exit_code = 0;
        if (!GetExitCodeProcess(process.value, &exit_code) || exit_code != STILL_ACTIVE)
        {
            std::cerr << "Target process ended; refresh PID/base before another observation.\n";
            return 3;
        }
        const auto result = cinematic_state::read_active(base, reader);
        std::uint8_t photo_active = 0;
        const bool photo_read = cinematic_state::detail::field(reader, base, 0x3EC258C, photo_active);
        SYSTEMTIME time{};
        GetSystemTime(&time);
        char utc[32]{};
        std::snprintf(utc, sizeof(utc), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", time.wYear,
                      time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
        std::cout << "{\"utc\":\"" << utc << "\",\"pid\":" << pid << ",\"active\":"
                  << (result.has_value() ? (*result ? "true" : "false") : "null")
                  << ",\"photo_active\":" << (photo_read ? (photo_active ? "true" : "false") : "null") << "}\n" << std::flush;
        observed_known = observed_known || result.has_value();
        if (index + 1 < samples)
            Sleep(static_cast<DWORD>(interval_ms));
    }
    return observed_known ? 0 : 1;
}
