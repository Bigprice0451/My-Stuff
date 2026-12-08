#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../src/supported_game.hpp"
#include <cstdio>
#include <thread>

// Pass a retail tll.exe and an empty scratch directory. All transient files are
// isolated in a new child directory. The game executable is only read.
int wmain(int argc, wchar_t **argv)
{
    using namespace supported_game;
    if (argc != 3) return 2;
    const auto retail = inspect(argv[1]);
    if (retail.target != Target::lost_legacy || retail.check != Check::matched)
    {
        std::puts(describe(retail).c_str());
        return 1;
    }
    std::wstring dir = std::wstring(argv[2]) + L"\\identity-" + std::to_wstring(GetCurrentProcessId());
    if (!CreateDirectoryW(dir.c_str(), nullptr)) return 1;
    std::wstring path = dir + L"\\tll.exe";
    const auto missing = inspect(path.c_str());
    bool ok = missing.check == Check::open_error && missing.error == ERROR_FILE_NOT_FOUND;
    ok = ok && inspect(L"unrelated.exe").check == Check::wrong_name;
    HANDLE lock = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock == INVALID_HANDLE_VALUE) { RemoveDirectoryW(dir.c_str()); return 1; }
    const auto busy = inspect(path.c_str());
    ok = ok && busy.check == Check::open_error && busy.error == ERROR_SHARING_VIOLATION;
    std::thread release([lock]{ Sleep(25); CloseHandle(lock); });
    const auto changed = inspect(path.c_str());
    release.join();
    ok = ok && changed.check == Check::different_build && changed.target == Target::unsupported;
    ok = ok && hex_digest(changed.digest) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
    ok = ok && describe(changed).find(hex_digest(retail.digest)) != std::string::npos;
    if (!DeleteFileW(path.c_str()) || !RemoveDirectoryW(dir.c_str())) return 1;
    std::puts(ok ? "Retail, missing, unrelated, held, released and changed executable cases passed." : "Identity test failed.");
    return ok ? 0 : 1;
}
