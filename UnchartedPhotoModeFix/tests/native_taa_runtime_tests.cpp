#include "../src/native_taa_runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" {
void native_taa_test_flag_call(void *, std::uint64_t, void *, std::uint64_t *);
void native_taa_test_jitter_call(std::uint64_t, void *, std::uint64_t *);
}

static void require(bool condition, const char *message)
{
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

int main()
{
    // Reserve virtual space at the actual relative offsets. Only touched
    // pages become physical; this is never mapped into the game process.
    constexpr std::size_t size = NATIVE_TAA_FSR2_QUALITY_RVA + 0x1000;
    auto *image = static_cast<std::uint8_t *>(VirtualAlloc(nullptr, size,
        MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    require(image != nullptr, "allocate test image");
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    constexpr std::uint8_t flag_code[] = {
        0x41,0x88,0x86,0xF3,0x14,0x01,0x00,0x48,0x8D,0x94,0x24,0xF0,0x00,0x00,0x00,0xC3
    };
    constexpr std::uint8_t jitter_code[] = {
        0x45,0x84,0xF6,0x74,0x29,0xC5,0xC8,0x57,0x05,0x52,0xF8,0x5F,0x01,0xC4,0xE2,0x79,0x18,0xC0,
        0xB8,0x01,0x00,0x00,0x00,0xC3
    };
    std::memcpy(image + NATIVE_TAA_FLAG_HOOK_RVA, flag_code, sizeof(flag_code));
    std::memcpy(image + NATIVE_TAA_JITTER_HOOK_RVA, jitter_code, sizeof(jitter_code));
    // Original JE destination: xor eax,eax; ret. The fallthrough returns one.
    const std::uint8_t zero_return[] = {0x31,0xC0,0xC3};
    std::memcpy(image + 0x15EECEF, zero_return, sizeof(zero_return));
    const std::uint32_t sign_bits[] = {0x80000000,0x80000000,0x80000000,0x80000000};
    std::memcpy(image + 0x2BEE520, sign_bits, sizeof(sign_bits));
    FlushInstructionCache(GetCurrentProcess(), image, size);

    native_taa::Runtime invalid_range;
    require(!invalid_range.install(base, 16), "reject incomplete image");
    native_taa::Runtime invalid_signature;
    image[NATIVE_TAA_FLAG_HOOK_RVA] ^= 1;
    require(!invalid_signature.install(base, size), "reject changed instruction signature");
    require(image[NATIVE_TAA_JITTER_HOOK_RVA] == 0x45, "failed guard did not patch other site");
    image[NATIVE_TAA_FLAG_HOOK_RVA] ^= 1;
    FlushInstructionCache(GetCurrentProcess(), image, size);

    native_taa::Runtime runtime;
    require(runtime.install(base, size), runtime.error());
    require(runtime.install(base, size), "same instance installation is idempotent");
    std::uint8_t installed_flag_jump[5]{}, installed_jitter_jump[5]{};
    std::memcpy(installed_flag_jump, image + NATIVE_TAA_FLAG_HOOK_RVA, 5);
    std::memcpy(installed_jitter_jump, image + NATIVE_TAA_JITTER_HOOK_RVA, 5);
    require(std::memcmp(image + NATIVE_TAA_FLAG_HOOK_RVA + 5, flag_code + 5, sizeof(flag_code) - 5) == 0 &&
            std::memcmp(image + NATIVE_TAA_JITTER_HOOK_RVA + 5, jitter_code + 5, sizeof(jitter_code) - 5) == 0,
            "near relays modify only five bytes; AVX tail remains native");
    std::vector<std::uint8_t> object(0x114F4);
    auto &photo = image[NATIVE_TAA_PHOTO_ACTIVE_RVA];
    auto &dlss = *reinterpret_cast<LONG *>(image + NATIVE_TAA_DLSS_QUALITY_RVA);
    auto &fsr2 = *reinterpret_cast<LONG *>(image + NATIVE_TAA_FSR2_QUALITY_RVA);
    constexpr std::uint64_t seed = 0x123456789ABCDE01ULL;
    auto execute = [&](bool disabled) {
        std::uint64_t flag_result[2]{}, jitter_result[2]{};
        native_taa_test_flag_call(object.data(), seed, image + NATIVE_TAA_FLAG_HOOK_RVA, flag_result);
        native_taa_test_jitter_call(seed, image + NATIVE_TAA_JITTER_HOOK_RVA, jitter_result);
        const auto expected = disabled ? seed & ~std::uint64_t{0xFF} : seed;
        require(object[0x114F3] == (disabled ? 0 : 1), "native TAA store and bypass behavior");
        require(flag_result[0] == expected, "only AL changed, upper RAX preserved");
        require((flag_result[1] & 1) == 1, "flag shim preserved incoming carry flag");
        require(jitter_result[0] == (disabled ? 0 : 1), "relocated conditional branch target");
        require(jitter_result[1] == expected, "only r14b changed, upper R14 preserved");
    };

    using native_taa::Status;
    require(runtime.toggle_in_photo_mode() == Status::outside_photo, "ignore F7 outside Photo");
    execute(false);
    photo = 1;
    require(runtime.status() == Status::native_on, "native state on entry");
    execute(false);
    std::uint64_t already_zero[2]{};
    native_taa_test_jitter_call(seed & ~std::uint64_t{0xFF},
        image + NATIVE_TAA_JITTER_HOOK_RVA, already_zero);
    require(already_zero[0] == 0 && already_zero[1] == (seed & ~std::uint64_t{0xFF}),
            "native zero-jitter branch remains zero when override is off");
    require(runtime.toggle_in_photo_mode() == Status::native_off, "F7 turns native TAA off");
    execute(true);
    const auto disabled_snapshot = runtime.snapshot();
    require(disabled_snapshot.flag_override_count == 1 && disabled_snapshot.jitter_override_count == 1,
            "both actual assembly shims executed");

    dlss = 1;
    require(runtime.toggle_in_photo_mode() == Status::reconstruction_bypass, "preserve DLSS/DLAA");
    execute(false);
    require(dlss == 1 && runtime.snapshot().flag_override_count == 1, "DLSS value and counters unchanged");
    dlss = 0; fsr2 = 1;
    require(runtime.status() == Status::reconstruction_bypass, "preserve FSR2");
    execute(false);
    fsr2 = 0;
    execute(true); // Selection is read at each hook, without another F7 press.

    photo = 0;
    execute(false); // Immediate native exit gate, before the host session reset.
    runtime.synchronize_photo_session();
    photo = 1;
    require(runtime.status() == Status::native_on, "no stale request across Photo sessions");
    execute(false);
    require(runtime.toggle_in_photo_mode() == Status::native_off, "second session toggle off");
    require(runtime.toggle_in_photo_mode() == Status::native_on, "second F7 restores native TAA");
    execute(false);
    runtime.reset_session();
    require(image[NATIVE_TAA_FLAG_HOOK_RVA] == 0xE9 && image[NATIVE_TAA_JITTER_HOOK_RVA] == 0xE9 &&
            std::memcmp(installed_flag_jump, image + NATIVE_TAA_FLAG_HOOK_RVA, 5) == 0 &&
            std::memcmp(installed_jitter_jump, image + NATIVE_TAA_JITTER_HOOK_RVA, 5) == 0,
            "F7 changes state only; startup hooks remain installed");
    std::puts("PASS: guarded installation, real relocated stubs, register/flag preservation, live reconstruction bypass, exit reset and on/off/on.");
    // Hooks and fixture memory intentionally share this test process lifetime.
    return 0;
}
