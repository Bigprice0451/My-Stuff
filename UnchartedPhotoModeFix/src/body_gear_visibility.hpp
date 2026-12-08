#pragma once
#include <Windows.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <string_view>
#include "waist_accessories.hpp"

namespace body_gear_visibility
{
using Address = std::uintptr_t;
inline bool pointer(Address p) { return p >= 0x10000 && p < 0x0000800000000000ULL && !(p & 7); }
template<class T> T field(const void *object, std::size_t offset)
{
    T value{};
    std::memcpy(&value, static_cast<const std::uint8_t *>(object) + offset, sizeof(value));
    return value;
}

// This matching uses whole Maya part names, never a substring such as "body"
// or "rope" that could suppress clothing, limbs or the active rope.
inline waist_accessories::Mask waist_part(std::string_view full_name)
{
    const auto last = full_name.rfind('|');
    if (last == std::string_view::npos || last == 0) return false;
    full_name = full_name.substr(0, last);
    const auto previous = full_name.rfind('|');
    if (previous == std::string_view::npos) return false;
    auto part = full_name.substr(previous + 1);
    if (part.size() >= 5 && part.substr(part.size() - 5, 4) == "_LOD" &&
        part.back() >= '1' && part.back() <= '3')
        part.remove_suffix(5);
    if(part=="rope_hook_lod0")return waist_accessories::grappling_hook;
    if(part=="pouch_bottom_lod0")return waist_accessories::pouch;
    if(part=="chloe_gun_holster")return waist_accessories::holster;
    return 0;
}

struct Masks
{
    std::uint64_t pouch=0,holster=0,hook=0;
    std::uint64_t alternate_parts=0, stock_parts=0;
    std::uint64_t boots=0, boot_legs=0, bare_legs=0;
    bool supports_shoes() const { return boots && boot_legs && bare_legs; }
    bool paired() const { return alternate_parts && stock_parts; }
    std::uint64_t appearance_hidden(bool alternate, bool shoes=true) const
    {
        if (!paired()) return 0;
        if (!alternate) return alternate_parts;
        if (shoes && supports_shoes()) return (stock_parts & ~boots) | bare_legs;
        return stock_parts | boot_legs;
    }
    std::uint64_t selected(waist_accessories::Mask hidden)const
    {
        return ((hidden&waist_accessories::pouch)?pouch:0)|
            ((hidden&waist_accessories::holster)?holster:0)|
            ((hidden&waist_accessories::grappling_hook)?hook:0);
    }
    std::uint64_t all()const{return pouch|holster|hook;}
};

struct ProcessReader
{
    template<class T> bool get(Address address, T &value) const
    {
        SIZE_T copied = 0;
        return address >= 0x10000 && address < 0x0000800000000000ULL - sizeof(T) &&
               ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address), &value,
                                 sizeof(T), &copied) && copied == sizeof(T);
    }
};

// Native GeometryDesc -> LODDesc -> SubMeshDesc. The native constructor
// 1880060 uses this same LOD ordinal to build the instance's 256-bit mask.
// All parsing is bounded and read-only. Unsupported/custom geometry fails open.
template<class Reader>
bool build_mask(Address geometry, unsigned lod, const Reader &reader, Masks &mask)
{
    mask = {};
    std::array<std::uint32_t, 4> header{};
    Address meshes = 0, levels = 0, level = 0, entries = 0;
    std::uint32_t count = 0;
    if (!pointer(geometry) || !reader.get(geometry, header) || header[0] != 30 || header[1] != 1 ||
        !header[2] || header[2] > 256 || !header[3] || header[3] > 12 || lod >= header[3] ||
        !reader.get(geometry + 0x28, meshes) || !pointer(meshes) ||
        !reader.get(geometry + 0x30, levels) || !pointer(levels) ||
        !reader.get(levels + lod * 8, level) || !pointer(level) ||
        !reader.get(level + 4, count) || !count || count > 64 ||
        !reader.get(level + 0x18, entries) || !pointer(entries)) return false;
    Masks selected{};
    for (unsigned ordinal = 0; ordinal < count; ++ordinal)
    {
        struct Entry { Address mesh; std::uint32_t index, reserved; } entry{};
        Address name = 0;
        std::array<char, 192> text{};
        if (!reader.get(entries + ordinal * sizeof(Entry), entry) || entry.index >= header[2] ||
            entry.mesh != meshes + entry.index * 0xb0 ||
            !reader.get(entry.mesh + 8, name) || !reader.get(name, text)) return false;
        const auto end = static_cast<const char *>(std::memchr(text.data(), '\0', text.size()));
        if (!end) return false;
        const std::string_view mesh_name(text.data(),static_cast<std::size_t>(end-text.data()));
        const auto part=waist_part(mesh_name);
        const auto bit=std::uint64_t{1}<<ordinal;
        if (mesh_name.starts_with("chloe|geometry_grp|chloe_g9|"))
        {
            selected.alternate_parts|=bit;
            if (mesh_name.ends_with("|Boot_Legs|skin")) selected.boot_legs|=bit;
            if (mesh_name.ends_with("|Legs|skin") || mesh_name.ends_with("|Toenails|skin")) selected.bare_legs|=bit;
        }
        else if (mesh_name.starts_with("chloe-head"))
        {
            // Both faces use the game's eyes, teeth, hair and scalp fix.
            // The face material has different shader ordinals across LODs.
            if (mesh_name.find("|head_fma_lod0") != std::string_view::npos)
            {
                Address material=0, asset=0;
                constexpr std::string_view face="objects/characters/chloe-single-dlc/head:";
                std::array<char,face.size()> prefix{};
                if (!reader.get(entry.mesh+0x50,material) || !pointer(material) ||
                    !reader.get(material,asset) || !reader.get(asset,prefix)) return false;
                if (std::string_view(prefix.data(),prefix.size())==face) selected.stock_parts|=bit;
            }
        }
        else
        {
            selected.stock_parts|=bit;
            const auto end_part=mesh_name.rfind('|');
            const auto parent=mesh_name.substr(0,end_part);
            const auto pos=parent.rfind('|');
            if (pos!=std::string_view::npos)
            {
                const auto part_name=parent.substr(pos+1);
                if (part_name=="boots_lod0" || part_name=="boots_lod0_LOD1" ||
                    part_name=="boots_lod0_LOD2" || part_name=="boots_lod0_LOD3") selected.boots|=bit;
            }
        }
        if(part==waist_accessories::pouch)selected.pouch|=bit;
        else if(part==waist_accessories::holster)selected.holster|=bit;
        else if(part==waist_accessories::grappling_hook)selected.hook|=bit;
    }
    mask = selected;
    return true;
}

// Kept on each renderer worker. No locks, allocations or asset/string reads on
// cache hits. A fresh owner generation and geometry identity are always read
// from the live native arguments; no cached pointer is ever dereferenced.
struct Cache
{
    struct Entry
    {
        Address geometry = 0;
        std::uint32_t generation = 0;
        unsigned lod = 0;
        Masks mask{};
    };
    std::array<Entry, 8> entries{};
    unsigned next = 0;
    template<class Reader>
    const Masks &get(Address geometry, std::uint32_t generation, unsigned lod, const Reader &reader)
    {
        for (const auto &entry : entries)
            if (entry.geometry == geometry && entry.generation == generation && entry.lod == lod)
                return entry.mask;
        Masks loaded{};
        if (!build_mask(geometry, lod, reader, loaded))
        {
            // Streaming can finish later in the same owner generation.
            static constexpr Masks unavailable{};
            return unavailable;
        }
        auto &entry = entries[next++ % entries.size()];
        entry = {geometry, generation, lod, loaded};
        return entry.mask;
    }
};

inline bool apply(const void *source, void *frame, const void *player, std::uint32_t generation,
                  Address vtable, waist_accessories::Mask hidden_items, bool alternate=false, bool *paired=nullptr, bool gear_connected=true, bool shoes=true, bool *shoe_assets=nullptr)
{
    if (!pointer(reinterpret_cast<Address>(source)) || !pointer(reinterpret_cast<Address>(frame)) ||
        !pointer(reinterpret_cast<Address>(player)) || !generation ||
        field<std::uint32_t>(source, 0x250) != generation || field<std::uint32_t>(player, 0xbc) != generation ||
        field<Address>(player, 0) != vtable || field<std::uint32_t>(player, 0x170) != 0x3f334972) return false;
    const auto visual = field<const void *>(player, 0x198);
    if (!pointer(reinterpret_cast<Address>(visual))) return false;
    const auto groups = field<const std::uint8_t *>(visual, 8);
    const auto count = field<std::uint32_t>(visual, 0x14);
    const auto lod = field<std::uint32_t>(source, 0x110);
    if (!pointer(reinterpret_cast<Address>(groups)) || !count || count > 32 || lod >= 12) return false;
    bool owned = false;
    for (unsigned g = 0; g < count; ++g)
    {
        const auto group = groups + g * 0x250;
        const auto levels = field<std::uint8_t>(group, 0x242);
        if (levels <= 12 && lod < levels && field<const void *>(group, lod * 0x20) == source &&
            pointer(field<Address>(group, lod * 0x20 + 0x10))) { owned = true; break; }
    }
    if (!owned) return false;
    const auto holder = field<const void *>(source, 0x1b0);
    if (!pointer(reinterpret_cast<Address>(holder))) return false;
    const auto geometry = field<Address>(holder, 0);
    if (!pointer(geometry)) return false;
    static thread_local Cache cache;
    const auto &masks = cache.get(geometry, generation, lod, ProcessReader{});
    if (paired) *paired=masks.paired();
    if (shoe_assets) *shoe_assets=masks.supports_shoes();
    if ((!masks.all() || !gear_connected) && !masks.paired()) return false;
    // 1930990 copies source +58 to frame +38, but 193147A consumes this mask
    // ONLY when frame +8 has dirty bit 2. Without it, the frame contains the
    // right mask while the rendered submeshes retain their old visibility.
    // Submit native visibility on OFF frames too: otherwise the last hidden
    // state survives indefinitely. Let the native consumer own its flags;
    // never change source masks or retain a pointer for later restoration.
    auto visible = field<std::uint64_t>(frame, 0x38);
    visible &= ~(masks.selected(hidden_items) | masks.appearance_hidden(alternate,shoes));
    std::memcpy(static_cast<std::uint8_t *>(frame) + 0x38, &visible, sizeof(visible));
    const auto dirty = field<std::uint32_t>(frame, 8) | std::uint32_t{4};
    std::memcpy(static_cast<std::uint8_t *>(frame) + 8, &dirty, sizeof(dirty));
    return true;
}
}
