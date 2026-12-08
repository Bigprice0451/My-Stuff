#include "../src/dlaa_refresh_runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" void dlaa_refresh_test_call(void *, std::uint64_t, std::uint64_t, void *, std::uint64_t *);
static void require(bool condition, const char *message)
{
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

int main()
{
    using namespace dlaa_refresh;
    require(next_ticket(2, true) == 5 && next_ticket(5, false) == 6, "packed mode plus monotonic generation");
    require(next_ticket(0, true) == 0 && next_ticket(-1, true) == 0 &&
            next_ticket(maximum_ticket, true) == 0 && next_ticket(maximum_ticket - 1, false) == 0,
            "ticket exhaustion cannot wrap");
    constexpr std::size_t size = 0x160C000;
    auto *image = static_cast<std::uint8_t *>(VirtualAlloc(nullptr, size,
        MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    require(image != nullptr, "test-only image allocated");
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    const std::uint8_t preconditions[] = {
        0x41,0x83,0xFA,0x07,0x75,0x4C,0x8B,0x87,0x14,0x15,0x01,0x00,
        0x83,0xFD,0x07,0x41,0xBA,0x06,0x00,0x00,0x00,0x41,0x8B,0xCA,0x41,0x0F,0x44,0xCD};
    const std::uint8_t original[] = {
        0x44,0x39,0x83,0x10,0x15,0x01,0x00,0x41,0x0F,0x45,0xCA,0x45,0x3B,0xCF,0xC3};
    const std::uint8_t resize_call[] = {0xE8,0xAC,0xF4,0x0B,0x00};
    const std::uint8_t resource_flag[] = {0x41,0xF6,0xC4,0x02};
    std::memcpy(image + 0x160AE39, preconditions, sizeof(preconditions));
    std::memcpy(image + DLAA_REFRESH_HOOK_RVA, original, sizeof(original));
    std::memcpy(image + 0x160B16F, resize_call, sizeof(resize_call));
    std::memcpy(image + 0x160B1F9, resource_flag, sizeof(resource_flag));
    FlushInstructionCache(GetCurrentProcess(), image, size);
    Runtime short_image;
    require(!short_image.install(base, 10, false), "incomplete image rejected");
    image[DLAA_REFRESH_HOOK_RVA] ^= 1;
    Runtime wrong_code;
    require(!wrong_code.install(base, size, false), "wrong instruction rejected");
    image[DLAA_REFRESH_HOOK_RVA] ^= 1;
    Runtime runtime;
    require(runtime.install(base, size, false), runtime.error());
    require(runtime.install(base, size, false), "installation idempotent");
    require(std::memcmp(image + DLAA_REFRESH_HOOK_RVA + 5, original + 5, sizeof(original) - 5) == 0,
            "near relay changes only five bytes; remainder stays native");

    std::vector<std::uint8_t> previous(0x11520);
    *reinterpret_cast<std::uint32_t *>(previous.data() + 0x11510) = 1;
    const auto execute = [&](std::uint64_t mode, std::uint64_t quality, std::uint64_t expected_flags)
    {
        std::uint64_t result[7]{};
        dlaa_refresh_test_call(previous.data(), mode, quality, image + DLAA_REFRESH_HOOK_RVA, result);
        require(result[0] == expected_flags, "native or requested rebuild flags");
        require(result[1] == mode && result[2] == quality && result[3] == 6 &&
            result[4] == 0x123456789ABCDEF0ULL && result[5] == mode, "live native registers preserved");
        require((result[6] & 0x41) == 0x40, "native final CMP flags preserved");
        require(*reinterpret_cast<std::uint32_t *>(previous.data() + 0x11510) == 1,
                "native quality snapshot never modified");
    };
    execute(1, 1, 0);
    require(runtime.request(true), "request queued");
    execute(1, 1, 0);
    require(runtime.snapshot().dispatched == 2, "gate closed until NGX hooks ready");
    runtime.activate();
    execute(2, 1, 0);
    require(runtime.snapshot().dispatched == 2, "FSR leaves DLAA request pending");
    execute(1, 0, 6); // Original quality mismatch still requests native rebuild.
    require(runtime.snapshot().dispatched == 2, "off quality does not consume request");
    execute(1, 1, 6);
    require(runtime.snapshot().hits == 1 && runtime.active_native_request(), "request dispatched exactly once");
    const auto native_ticket = runtime.dispatched_ticket();
    execute(1, 1, 0);
    require(runtime.snapshot().hits == 1, "no repeated rebuild while creation pending");
    dlaa_runtime::CreationReport native{3440,1440,3440,1440,63,1,true,true};
    runtime.creation_finished(native_ticket, native);
    require(!runtime.snapshot().pending(), "native creation acknowledges ticket");
    require(runtime.request(false), "disable queued");
    execute(1, 1, 6);
    const auto upscale_ticket = runtime.dispatched_ticket();
    runtime.creation_finished(native_ticket, native);
    require(runtime.snapshot().pending(), "late previous creation cannot acknowledge newer request");
    runtime.creation_finished(upscale_ticket, native);
    require(runtime.snapshot().last_request_failed(), "wrong creation dimensions diagnosed");
    dlaa_runtime::CreationReport upscale{2293,960,3440,1440,63,1,true,true};
    runtime.creation_finished(upscale_ticket, upscale);
    require(!runtime.snapshot().pending() && !runtime.snapshot().last_request_failed(), "native DLSS restored");
    require(runtime.request(true) && runtime.request(false), "rapid requests queued");
    const auto final_request = runtime.snapshot().requested;
    execute(1, 1, 6);
    require(runtime.dispatched_ticket() == final_request && !runtime.active_native_request(),
            "rapid changes coalesce to complete newest mode ticket");
    execute(1, 2, 6);
    require(runtime.snapshot().hits == 3, "native quality change still works without another request claim");
    upscale.result = 0xBAD00005;
    runtime.creation_finished(final_request, upscale);
    require(runtime.snapshot().last_request_failed(), "failed native creation reported");
    execute(1, 1, 0);
    require(runtime.snapshot().hits == 3, "failed creation does not spin rebuilds");
    std::puts("DLAA actual midpoint, register/flag, ticket, coalescing, failure and MinHook tests passed");
    // The production hook lifetime is process-long; retain the test image until
    // this isolated process exits, just as the live game image remains loaded.
}
