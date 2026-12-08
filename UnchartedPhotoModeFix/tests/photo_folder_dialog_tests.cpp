#include "../src/photo_folder_dialog.hpp"
#include <cstdio>
#include <cstdlib>

extern "C" {
extern const unsigned char photo_folder_fixture_begin[];
extern const unsigned char photo_folder_fixture_signature[];
extern const unsigned char photo_folder_fixture_end[];
}
static void check(bool value, const char *message)
{
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
struct Dialog { void **vtable; HWND observed; int calls; HRESULT result; };
static HRESULT show(Dialog *dialog, HWND owner)
{
    dialog->observed = owner;
    ++dialog->calls;
    return dialog->result;
}
int main()
{
    using photo_folder_dialog::Runtime;
    Runtime rejected;
    check(!rejected.install(0, 0), "invalid image rejected");
    const auto size = Runtime::signature_rva + 0x1000;
    auto *memory = static_cast<unsigned char *>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    check(memory != nullptr, "fixture allocation");
    auto *entry = memory + Runtime::signature_rva - (photo_folder_fixture_signature - photo_folder_fixture_begin);
    std::memcpy(entry, photo_folder_fixture_begin, photo_folder_fixture_end - photo_folder_fixture_begin);
    FlushInstructionCache(GetCurrentProcess(), entry, photo_folder_fixture_end - photo_folder_fixture_begin);
    using Invoke = HRESULT (*)(Dialog *);
    auto invoke = reinterpret_cast<Invoke>(entry);
    void *vtable[4] = {nullptr, nullptr, nullptr, reinterpret_cast<void *>(&show)};
    Dialog dialog{vtable, nullptr, 0, HRESULT_FROM_WIN32(ERROR_CANCELLED)};
    check(invoke(&dialog) == dialog.result && dialog.calls == 1 && !dialog.observed, "native cancellation and null owner");
    Runtime runtime;
    if (!runtime.install(reinterpret_cast<std::uintptr_t>(memory), size))
    {
        std::fprintf(stderr, "%s\n", runtime.error());
        for (unsigned i = 0; i < Runtime::signature.size(); ++i)
            std::fprintf(stderr, "%02X ", memory[Runtime::signature_rva + i]);
        check(false, "real MinHook installation");
    }
    check(invoke(&dialog) == dialog.result && dialog.calls == 2 && !dialog.observed, "pass-through without window");
    HWND window = CreateWindowExW(0, L"STATIC", L"Photo folder test", WS_OVERLAPPEDWINDOW, 0, 0, 20, 20, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    check(window != nullptr, "hidden owner creation");
    runtime.set_window(window);
    check(invoke(&dialog) == dialog.result && dialog.observed == window && dialog.calls == 3, "owner supplied and cancellation preserved");
    dialog.result = S_OK;
    check(invoke(&dialog) == S_OK && dialog.observed == window && dialog.calls == 4, "success and exactly one original call");
    runtime.clear_window();
    check(invoke(&dialog) == S_OK && !dialog.observed, "runtime destruction clears owner");
    runtime.set_window(reinterpret_cast<HWND>(1));
    check(invoke(&dialog) == S_OK && !dialog.observed, "invalid window rejected");
    check(runtime.calls() == 5, "hook invocation diagnostics");
    DestroyWindow(window);
    check(MH_DisableHook(memory + Runtime::signature_rva + 7) == MH_OK, "fixture hook disabled");
    check(MH_RemoveHook(memory + Runtime::signature_rva + 7) == MH_OK, "fixture hook removed");
    VirtualFree(memory, 0, MEM_RELEASE);
    std::puts("Photo folder dialog: native call, owner, cancel, success, cleanup and invalid-input checks passed.");
}
