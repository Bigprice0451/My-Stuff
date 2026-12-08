#pragma once

#include <Windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdint>
#include <cwchar>
#include <string>

namespace supported_game
{
enum class Target : std::uint8_t
{
    unsupported,
    lost_legacy,
    uncharted4
};

struct Identity
{
    const wchar_t *filename;
    std::array<std::uint8_t, 32> sha256;
    Target target;
};

inline constexpr Identity identities[] = {
    {L"tll.exe",
     {0xD6,0xAE,0xAF,0xB1,0xAD,0x7E,0xC4,0x28,0xCC,0x0B,0x48,0x49,0xFD,0x45,0xB0,0xDF,
      0xB1,0x34,0x9E,0x00,0x14,0x2B,0x79,0x11,0xD6,0x3B,0x40,0x7A,0xA4,0xC1,0xA7,0x3A},
     Target::lost_legacy},
    {L"u4.exe",
     {0x02,0x3E,0xAF,0x8F,0xA9,0x69,0x14,0x82,0x66,0x14,0x9A,0x48,0xBA,0xDA,0x2B,0x38,
      0x30,0xC4,0x3C,0x26,0x7F,0x18,0x50,0xC4,0xD3,0x97,0xDE,0xD1,0xB1,0x88,0x5C,0x80},
     Target::uncharted4}
};

inline const Identity *identity_for_filename(const wchar_t *path)
{
    if (!path) return nullptr;
    const auto *filename = ::wcsrchr(path, L'\\');
    filename = filename ? filename + 1 : path;
    for (const auto &identity : identities)
        if (_wcsicmp(filename, identity.filename) == 0) return &identity;
    return nullptr;
}


enum class Check { matched, wrong_name, path_error, open_error, read_error, hash_error, different_build };
struct Inspection
{
    Target target = Target::unsupported;
    Check check = Check::wrong_name;
    DWORD error = 0;
    std::array<std::uint8_t, 32> digest{};
    const Identity *expected = nullptr;
};

inline std::wstring disk_path(std::wstring path)
{
    if (path.compare(0, 4, L"\\\\?\\") == 0) return path;
    if (path.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + path.substr(2);
    if (path.size() >= 3 && path[1] == L':' && path[2] == L'\\') return L"\\\\?\\" + path;
    return path;
}

inline Inspection inspect(const wchar_t *path)
{
    Inspection result;
    result.expected = identity_for_filename(path);
    if (!result.expected) return result;

    const auto filename = disk_path(path);
    HANDLE file = INVALID_HANDLE_VALUE;
    // A launcher or scanner can briefly hold an incompatible handle at startup.
    for (unsigned attempt = 0; attempt < 3; ++attempt)
    {
        file = CreateFileW(filename.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file != INVALID_HANDLE_VALUE) break;
        result.check = Check::open_error;
        result.error = GetLastError();
        if (attempt == 2 || (result.error != ERROR_SHARING_VIOLATION && result.error != ERROR_LOCK_VIOLATION))
            return result;
        Sleep(50);
    }

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    auto status = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    if (status >= 0) status = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    result.check = Check::hash_error;
    std::array<std::uint8_t, 65536> buffer{};
    while (status >= 0)
    {
        DWORD count = 0;
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr))
        {
            result.check = Check::read_error;
            result.error = GetLastError();
            break;
        }
        if (count == 0)
        {
            status = BCryptFinishHash(hash, result.digest.data(), static_cast<ULONG>(result.digest.size()), 0);
            if (status >= 0)
            {
                result.check = result.digest == result.expected->sha256 ? Check::matched : Check::different_build;
                result.error = 0;
                if (result.check == Check::matched) result.target = result.expected->target;
            }
            break;
        }
        status = BCryptHashData(hash, buffer.data(), count, 0);
    }
    if (status < 0) result.error = static_cast<DWORD>(status);
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return result;
}

inline std::string hex_digest(const std::array<std::uint8_t, 32> &bytes)
{
    const char *digits = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (const auto byte : bytes) { out += digits[byte >> 4]; out += digits[byte & 15]; }
    return out;
}

inline std::string describe(const Inspection &result)
{
    const std::string code = " (error " + std::to_string(result.error) + ").";
    switch (result.check)
    {
    case Check::matched: return "Game executable verified.";
    case Check::wrong_name: return "This add-on supports tll.exe and u4.exe. Check which executable the launcher selected.";
    case Check::path_error: return "Windows could not identify the running executable" + code;
    case Check::open_error: return "Windows could not open the game executable for verification" + code + " Finish any update, then restart the game.";
    case Check::read_error: return "Windows could not finish reading the game executable" + code + " Verify the game files and restart.";
    case Check::hash_error: return "Windows could not calculate the executable SHA-256" + code;
    case Check::different_build:
        return "Unrecognized game build. SHA-256 " + hex_digest(result.digest) +
            ". Supported SHA-256 " + hex_digest(result.expected->sha256) +
            ". Verify the game files. If this persists, report your storefront, build number and this message.";
    }
    return {};
}

inline const Inspection &current_inspection()
{
    static const Inspection result = [] {
        wchar_t path[32768]{};
        const auto count = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
        if (count && count < std::size(path)) return inspect(path);
        Inspection failure;
        failure.check = Check::path_error;
        failure.error = count ? ERROR_INSUFFICIENT_BUFFER : GetLastError();
        return failure;
    }();
    return result;
}

inline const std::string &current_message()
{
    static const std::string message = describe(current_inspection());
    return message;
}

inline Target identify(const wchar_t *path) { return inspect(path).target; }
inline bool matches(const wchar_t *path) { return identify(path) != Target::unsupported; }
inline Target current() { return current_inspection().target; }
} // namespace supported_game
