#include "../src/cinematic_state.hpp"

#include <cassert>
#include <iostream>
#include <map>

namespace
{
constexpr std::uintptr_t base = 0x140000000, manager = 0x100000, node = 0x110000;
constexpr std::uintptr_t process = 0x120000, state = 0x130000, current = 0x140000;
constexpr std::uintptr_t descriptor = 0x150000, pending = 0x160000;

struct Memory
{
    std::map<std::uintptr_t, std::uint8_t> bytes;
    bool tear_handle = false;
    int handle_reads = 0;

    template <typename T> void put(std::uintptr_t address, const T &value)
    {
        const auto data = reinterpret_cast<const std::uint8_t *>(&value);
        for (std::size_t index = 0; index < sizeof(value); ++index)
            bytes[address + index] = data[index];
    }
    void pointer(std::uintptr_t address, std::uintptr_t value) { put(address, value); }
    void word(std::uintptr_t address, std::uint32_t value) { put(address, value); }
    void byte(std::uintptr_t address, std::uint8_t value) { put(address, value); }
    bool operator()(std::uintptr_t address, void *destination, std::size_t size)
    {
        if (address == node + 8 && ++handle_reads == 2 && tear_handle)
            pointer(address, process + 0x1000);
        auto output = static_cast<std::uint8_t *>(destination);
        for (std::size_t index = 0; index < size; ++index)
        {
            const auto found = bytes.find(address + index);
            if (found == bytes.end())
                return false;
            output[index] = found->second;
        }
        return true;
    }
    Memory()
    {
        put(base + 0x1D00324, std::array<std::uint8_t, 7>{0x48,0x8B,0x05,0x4D,0x61,0xF6,0x04});
        put(base + 0x1D03AE8, std::array<std::uint8_t, 8>{0xC5,0xF8,0x10,0x81,0x88,0x00,0x00,0x00});
        put(base + 0x1E8D731, std::array<std::uint8_t, 7>{0x4D,0x8B,0x9F,0xC0,0x00,0x00,0x00});
        put(base + 0x1C81960, std::array<std::uint8_t, 4>{0x83,0x79,0x08,0x04});
        pointer(base + 0x371A340, base + 0x2B63370);
        word(base + 0x371A348, 0);
        pointer(base + 0x6C66478, manager);
        pointer(manager + 0x88, node);
        word(manager + 0x90, 1173);
        byte(manager + 0xA8,0);
        put(manager + 0xB0,std::int64_t{0});
        pointer(node + 8, process);
        pointer(process, base + 0x2B957A8);
        word(process + 0xBC, 1173);
        byte(process + 0x308, 0);
        byte(process + 0x338, 0);
        pointer(process + 0xC0, state);
        pointer(state, current);
        pointer(state + 8, 0);
        pointer(current + 0x10, descriptor);
        word(descriptor + 0x18, 0x24AC1F3B);
    }
};
}

int main()
{
    using cinematic_state::read_active;
    Memory playing;
    assert(read_active(base, playing) == true);

    Memory idle;
    idle.word(descriptor + 0x18, 0xAB2104B9);
    assert(read_active(base, idle) == false);
    idle.pointer(state + 8, pending);
    idle.word(pending + 0x18, 0x24AC1F3B);
    assert(read_active(base, idle) == true); // Playing is queued before entry.

    Memory leaving;
    leaving.pointer(state + 8, pending);
    leaving.word(pending + 0x18, 0xAB2104B9);
    assert(read_active(base, leaving) == false); // Idle is queued before exit.
    leaving.byte(process + 0x308, 1);
    assert(read_active(base, leaving) == true); // Native end-transition extension.
    leaving.byte(process + 0x308, 0);
    leaving.byte(process + 0x338, 1);
    assert(read_active(base, leaving) == true);

    Memory absent;
    absent.pointer(manager + 0x88, 0);
    absent.word(manager + 0x90, 0);
    assert(read_active(base, absent) == false);
    absent.byte(manager+0xA8,1);
    absent.put(manager+0xB0,-0x4000000000000000LL);
    assert(!read_active(base,absent).has_value()); // Exact live-scene publication gap.
    assert(cinematic_state::detail::handle_active(absent,base,node,1173)==true);
    absent.pointer(manager+0x88,node);absent.word(manager+0x90,1173);
    assert(read_active(base,absent)==true); // Republishing immediately resolves unknown.
    absent.pointer(manager+0x88,0);absent.word(manager+0x90,0);
    absent.byte(manager+0xA8,0);
    assert(read_active(base,absent)==false); // Next empty frame has no previous scene.
    absent.byte(manager+0xA8,2);
    assert(!read_active(base,absent).has_value()); // Malformed marker cannot certify inactivity.
    absent.byte(manager+0xA8,0);
    absent.pointer(base + 0x6C66478, 0);
    assert(!read_active(base, absent).has_value()); // Unavailable manager, not an observed ending.

    Memory expired;
    expired.word(process + 0xBC, 1174);
    assert(read_active(base, expired) == false);
    Memory wrong_type;
    wrong_type.pointer(process, base + 0x2BB7D50);
    assert(!read_active(base, wrong_type).has_value());
    Memory bad_code;
    bad_code.byte(base + 0x1D00324, 0x90);
    assert(!read_active(base, bad_code).has_value());
    Memory inaccessible;
    inaccessible.bytes.erase(current + 0x10);
    assert(!read_active(base, inaccessible).has_value());
    Memory torn;
    torn.tear_handle = true;
    assert(!read_active(base, torn).has_value());

    Memory movie;
    movie.pointer(manager + 0x88, 0);
    movie.word(manager + 0x90, 0);
    movie.word(base + 0x371A348, 4);
    assert(read_active(base, movie) == true);
    movie.pointer(base + 0x371A340, 0);
    assert(!read_active(base, movie).has_value());

    std::cout << "Cinematic active/idle/transition, movie, type, signature, stale and torn-read tests passed.\n";
}
