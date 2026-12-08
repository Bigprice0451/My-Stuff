#include "../src/body_gear_visibility.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
using namespace body_gear_visibility;
unsigned checks = 0;
void require(bool condition, const char *message)
{
    ++checks;
    if (!condition) { std::fprintf(stderr, "%s\n", message); std::exit(1); }
}
template<class T> void put(void *p, unsigned at, T value)
{ std::memcpy(static_cast<std::uint8_t *>(p) + at, &value, sizeof(value)); }
struct Reader
{
    mutable unsigned calls = 0;
    template<class T> bool get(Address p, T &value) const
    { ++calls; return ProcessReader{}.get(p, value); }
};

// Execute the game's actual dirty-bit gate and submesh-flag loop in an isolated
// fixture. This is the consumer the original mask-only tests failed to cover.
// The block has only local relative branches: no game calls or global accesses.
class NativeVisibilityConsumer
{
    void *code_ = nullptr;
public:
    explicit NativeVisibilityConsumer(const char *game_image)
    {
        std::ifstream input(game_image, std::ios::binary);
        const std::vector<char> file{std::istreambuf_iterator<char>(input), {}};
        require(file.size() > sizeof(IMAGE_DOS_HEADER), "native fixture image missing");
        const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data());
        require(dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0 &&
                static_cast<std::size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) < file.size(), "DOS header");
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data() + dos->e_lfanew);
        require(nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.NumberOfSections < 96, "PE header");
        const auto sections = IMAGE_FIRST_SECTION(nt);
        require(reinterpret_cast<const char *>(sections + nt->FileHeader.NumberOfSections) <= file.data() + file.size(), "section bounds");
        constexpr unsigned begin = 0x193147A, length = 0x193150E - begin;
        const char *native = nullptr;
        for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        {
            const auto &s = sections[i];
            if (begin >= s.VirtualAddress && begin - s.VirtualAddress + length <= s.SizeOfRawData)
            {
                const auto offset = s.PointerToRawData + begin - s.VirtualAddress;
                require(static_cast<std::size_t>(offset) + length <= file.size(), "native block bounds");
                native = file.data() + offset;
                break;
            }
        }
        require(native != nullptr, "native visibility block missing");
        // Preserve callee-saved registers; r12=source, r13=frame, r15d=zero.
        const std::uint8_t prologue[]{0x41,0x54,0x41,0x55,0x41,0x57,0x49,0x89,0xCC,0x49,0x89,0xD5,0x45,0x31,0xFF};
        const std::uint8_t epilogue[]{0x41,0x5F,0x41,0x5D,0x41,0x5C,0xC3};
        const auto size = sizeof(prologue) + length + sizeof(epilogue);
        code_ = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        require(code_ != nullptr, "consumer allocation");
        auto *p = static_cast<std::uint8_t *>(code_);
        std::memcpy(p, prologue, sizeof(prologue));
        std::memcpy(p + sizeof(prologue), native, length);
        std::memcpy(p + sizeof(prologue) + length, epilogue, sizeof(epilogue));
        DWORD previous = 0;
        require(VirtualProtect(code_, size, PAGE_EXECUTE_READ, &previous) != 0, "consumer protection");
        require(FlushInstructionCache(GetCurrentProcess(), code_, size) != 0, "consumer instruction cache");
    }
    ~NativeVisibilityConsumer() { if (code_) VirtualFree(code_, 0, MEM_RELEASE); }
    void operator()(const void *source, const void *frame) const
    { reinterpret_cast<void (*)(const void *, const void *)>(code_)(source, frame); }
};
}

int main(int argc, char **argv)
{
    using namespace body_gear_visibility;
    require(argc == 2, "hash-checked game image required");
    NativeVisibilityConsumer consume(argv[1]);
    require(waist_part("chloe|geometry|rope_hook_lod0|shape"), "rope part missing");
    require(waist_part("chloe-lod1|geometry|pouch_bottom_lod0_LOD1|shape"), "pouch LOD missing");
    require(waist_part("chloe-lod3|geometry|chloe_gun_holster_LOD3|shape"), "holster LOD missing");
    for (const auto name : {"chloe|body|pants|shape", "chloe|geometry|watch|shape", "rope_hook_lod0",
                           "chloe|geometry|rope_hook_lod0_extra|shape", "chloe|chloe_gun_holster_LOD9|shape"})
        require(!waist_part(name), "unrelated geometry selected");

    alignas(16) std::array<std::uint8_t,0x80> geometry{},level{};
    alignas(16) std::array<std::uint8_t,0xb0*4> meshes{};
    alignas(16) std::array<Address,1> levels{reinterpret_cast<Address>(level.data())};
    struct Entry { Address mesh; std::uint32_t index, reserved; };
    // Deliberately permuted indices: visibility bits follow LOD ordinals, not
    // global mesh indices. Native constructors 1880060/192E590 use this layout.
    alignas(16) std::array<Entry,3> entries{{
        {reinterpret_cast<Address>(meshes.data()+0xb0*3),3,0},
        {reinterpret_cast<Address>(meshes.data()+0xb0),1,0},
        {reinterpret_cast<Address>(meshes.data()),0,0}}};
    std::array<std::array<char,192>,4> names{};
    std::strcpy(names[0].data(),"chloe|geometry|chloe_gun_holster|shape");
    std::strcpy(names[1].data(),"chloe|geometry|pants|shape");
    std::strcpy(names[2].data(),"chloe|geometry|watch|shape");
    std::strcpy(names[3].data(),"chloe|geometry|pouch_bottom_lod0|shape");
    for(unsigned i=0;i<4;++i)put(meshes.data(),i*0xb0+8,names[i].data());
    put(geometry.data(),0,std::array<std::uint32_t,4>{30,1,4,1});
    put(geometry.data(),0x28,meshes.data());put(geometry.data(),0x30,levels.data());
    put(level.data(),4,std::uint32_t{3});put(level.data(),0x18,entries.data());
    Reader reader;Masks mask{};const auto g=reinterpret_cast<Address>(geometry.data());
    require(build_mask(g,0,reader,mask)&&mask.all()==5,"LOD ordinal mask incorrect");
    Cache cache;require(cache.get(g,10,0,reader).all()==5,"cache missed mask");
    const auto reads=reader.calls;
    for(unsigned i=0;i<10000;++i)require(cache.get(g,10,0,reader).all()==5,"cached mask drift");
    for(unsigned selected=0;selected<=waist_accessories::all;++selected)
    {
        const auto expected=((selected&waist_accessories::pouch)?1u:0u)|((selected&waist_accessories::holster)?4u:0u);
        require(cache.get(g,10,0,reader).selected(selected)==expected,"selective cache mask mismatch");
    }
    require(reader.calls==reads,"metadata reread on hot path");
    require(cache.get(g,11,0,reader).all()==5&&reader.calls>reads,"new owner did not invalidate cache");
    require(!build_mask(g,1,reader,mask)&&mask.all()==0,"invalid LOD accepted");
    put(level.data(),4,std::uint32_t{65});require(!build_mask(g,0,reader,mask)&&mask.all()==0,"oversized mask accepted");
    put(level.data(),4,std::uint32_t{3});entries[2].index=4;
    require(!build_mask(g,0,reader,mask)&&mask.all()==0,"partial result survived corrupt mesh link");entries[2].index=0;
    names[1].fill('x');require(!build_mask(g,0,reader,mask)&&mask.all()==0,"unterminated name accepted");
    Cache streaming_cache;
    require(!streaming_cache.get(g,20,0,reader).all(),"incomplete name was accepted");
    names[1].fill(0);std::strcpy(names[1].data(),"chloe|geometry|pants|shape");
    require(streaming_cache.get(g,20,0,reader).all()==5,"transient read poisoned the LOD cache");
    require(!build_mask(0x10000,0,reader,mask)&&mask.all()==0,"unreadable geometry accepted");

    // The package identifies additional geometry by its complete authored
    // group prefix. A fresh native frame can switch the two appearances.
    std::strcpy(names[1].data(),"chloe|geometry_grp|chloe_g9|torso");
    require(build_mask(g,0,reader,mask) && mask.paired(), "paired asset recognized");
    require(mask.appearance_hidden(false)==2 && mask.appearance_hidden(true)==5,
            "original and alternate hide complementary LOD ordinals");
    const auto saved_names=names;
    std::strcpy(names[3].data(),"chloe-lod2|geometry_grp|u4_chloe_body_new|boots_lod0_LOD2|shape");
    std::strcpy(names[1].data(),"chloe|geometry_grp|chloe_g9|Boot_Legs|skin");
    std::strcpy(names[0].data(),"chloe|geometry_grp|chloe_g9|Legs|skin");
    require(build_mask(g,0,reader,mask) && mask.supports_shoes() && mask.appearance_hidden(true)==4 &&
            mask.appearance_hidden(true,false)==3 && mask.appearance_hidden(false)==6,"stock, boots and bare legs switch separately");
    names=saved_names;
    std::strcpy(names[3].data(),"chloe-head-lod2|geometry_grp|u4_chloe_head_new|head_fma_lod0_LOD2|face");
    std::strcpy(names[0].data(),"chloe-head-lod2|geometry_grp|u4_chloe_head_new|eye_fma_lod0_LOD2|eyes");
    const char *face_name="objects/characters/chloe-single-dlc/head:default";
    put(meshes.data(),3*0xb0+0x50,&face_name);
    require(build_mask(g,0,reader,mask) && mask.paired() && mask.appearance_hidden(true)==1 &&
            mask.appearance_hidden(false)==2,"paired face keeps retail eyes on both models");
    face_name="objects/characters/chloe-single-dlc/head-scalp-fix:default";
    require(build_mask(g,0,reader,mask) && mask.stock_parts==0,"scalp fix remains shared");
    names=saved_names;
    std::strcpy(names[1].data(),"chloe|geometry|pants|shape");
    require(build_mask(g,0,reader,mask) && !mask.paired() && mask.appearance_hidden(true)==0,
            "unmodified asset retains native appearance");
    alignas(16) std::array<std::uint8_t,0x280> player{},source{};
    alignas(16) std::array<std::uint8_t,0x250> group{};
    alignas(16) std::array<std::uint8_t,0x30> visual{};
    alignas(16) std::array<std::uint8_t,0xe0> frame{};
    alignas(16) std::array<std::uint8_t,0x198> mesh_instance{};
    alignas(16) std::array<std::uint8_t,0x400*3> submeshes{};
    alignas(16) Address holder=g;
    const Address vt=0x12345000;
    put(player.data(),0,vt);put(player.data(),0xbc,std::uint32_t{99});put(player.data(),0x170,std::uint32_t{0x3f334972});
    put(player.data(),0x198,visual.data());put(visual.data(),8,group.data());put(visual.data(),0x14,std::uint32_t{1});
    put(group.data(),0,source.data());put(group.data(),0x10,geometry.data());put(group.data(),0x242,std::uint8_t{1});
    put(source.data(),0x250,std::uint32_t{99});put(source.data(),0x1b0,&holder);
    put(source.data(),0x1d0,mesh_instance.data());
    put(mesh_instance.data(),0x188,std::uint32_t{3});put(mesh_instance.data(),0x190,submeshes.data());
    for(unsigned i=0;i<3;++i)put(submeshes.data(),i*0x400+0x20,std::uint32_t{0x680ff});
    put(source.data(),0x58,std::uint64_t{0xffff});frame.fill(0xa5);put(frame.data(),0x38,std::uint64_t{0xfffe});
    put(frame.data(),8,std::uint32_t{0x102});
    const auto original_source=source,original_player=player;const auto native_frame=frame;
    const auto visible_submeshes=submeshes;
    // Reproduce C3B0: correct hidden mask, no dirty bit, no rendered change.
    put(frame.data(),0x38,std::uint64_t{0xfffa});consume(source.data(),frame.data());
    require(submeshes==visible_submeshes,"native regression fixture did not reproduce stale visibility");
    frame=native_frame;
    require(apply(source.data(),frame.data(),player.data(),99,vt,waist_accessories::all),"owned body filter did not apply");
    require(field<std::uint64_t>(frame.data(),0x38)==0xfffa,"filter unhid a native-hidden bit");
    require(field<std::uint32_t>(frame.data(),8)==0x106,"visibility dirty bit or other dirty flags lost");
    for(unsigned i=0;i<frame.size();++i)if((i<8||i>=12)&&(i<0x38||i>=0x40))require(frame[i]==native_frame[i],"unrelated render field changed");
    consume(source.data(),frame.data());
    require(field<std::uint32_t>(submeshes.data(),0x20)==0x480ff,"pouch still rendered");
    require(field<std::uint32_t>(submeshes.data(),0x420)==0x680ff,"pants hidden");
    require(field<std::uint32_t>(submeshes.data(),0x820)==0x480ff,"holster still rendered");
    require(source==original_source&&player==original_player,"persistent native state mutated");
    frame=native_frame;put(player.data(),0xbc,std::uint32_t{100});
    require(!apply(source.data(),frame.data(),player.data(),99,vt,waist_accessories::all)&&frame==native_frame,"stale owner modified");
    put(player.data(),0xbc,std::uint32_t{99});put(group.data(),0,static_cast<void *>(nullptr));
    require(!apply(source.data(),frame.data(),player.data(),99,vt,0u)&&frame==native_frame,"unowned body modified on restore");
    put(group.data(),0,source.data());
    // Fresh OFF copies must resubmit native visibility; a native-hidden part
    // stays hidden. Repeated toggles must not accumulate or need Reattach.
    for(unsigned i=0;i<20;++i)
    {
        const bool hide=(i&1)==0;frame=native_frame;
        require(apply(source.data(),frame.data(),player.data(),99,vt,hide?waist_accessories::all:0u),"toggle not submitted");
        consume(source.data(),frame.data());
        require(field<std::uint32_t>(submeshes.data(),0x20)==0x480ff,"native-hidden pouch restored");
        require(field<std::uint32_t>(submeshes.data(),0x820)==(hide?0x480ffu:0x680ffu),"holster toggle failed");
        require(source==original_source&&player==original_player,"toggle altered source");
    }
    frame=native_frame;put(frame.data(),0x38,std::uint64_t{0xffff});
    require(apply(source.data(),frame.data(),player.data(),99,vt,0u),"fully visible restore not submitted");
    consume(source.data(),frame.data());require(submeshes==visible_submeshes,"complete native restoration failed");
    // The actual native consumer must hide each category independently and
    // restore the others on the very next frame, including changing selections.
    for(unsigned selected=0;selected<=waist_accessories::all;++selected)
    {
        frame=native_frame;put(frame.data(),0x38,std::uint64_t{0xffff});
        require(apply(source.data(),frame.data(),player.data(),99,vt,selected),"selective frame not submitted");
        consume(source.data(),frame.data());
        require(field<std::uint32_t>(submeshes.data(),0x20)==((selected&waist_accessories::pouch)?0x480ffu:0x680ffu),"individual pouch visibility");
        require(field<std::uint32_t>(submeshes.data(),0x820)==((selected&waist_accessories::holster)?0x480ffu:0x680ffu),"individual holster visibility");
        require(field<std::uint32_t>(submeshes.data(),0x420)==0x680ffu,"individual toggle hid clothing");
        require(source==original_source&&player==original_player,"selective toggle altered source");
    }
    // Reuse the fixture's clothing ordinal as a hook for a fresh generation;
    // no game asset or cached ownership pointer is changed.
    std::strcpy(names[1].data(),"chloe|geometry|rope_hook_lod0_LOD2|shape");
    put(player.data(),0xbc,std::uint32_t{100});put(source.data(),0x250,std::uint32_t{100});
    for(unsigned selected=0;selected<=waist_accessories::all;++selected)
    {
        frame=native_frame;put(frame.data(),0x38,std::uint64_t{0xffff});
        require(apply(source.data(),frame.data(),player.data(),100,vt,selected),"fresh-generation hook selection");
        consume(source.data(),frame.data());
        require(field<std::uint32_t>(submeshes.data(),0x420)==((selected&waist_accessories::grappling_hook)?0x480ffu:0x680ffu),"individual hook visibility");
    }
    // Auxiliary depth/shadow copies may exclude other native parts. A
    // narrower mask must still lose both the stock shirt and the pants.
    std::strcpy(names[0].data(),"chloe|geometry|pants_lod0|shape");
    std::strcpy(names[1].data(),"chloe|geometry_grp|chloe_g9|Body|skin");
    std::strcpy(names[3].data(),"chloe|geometry|jacket_lod0|shape");
    put(player.data(),0xbc,std::uint32_t{101});put(source.data(),0x250,std::uint32_t{101});
    for(unsigned pass_mask=0;pass_mask<8;++pass_mask)
    {
        for(bool alternate : {false,true})
        {
            frame=native_frame;put(frame.data(),0x38,std::uint64_t{pass_mask});
            require(apply(source.data(),frame.data(),player.data(),101,vt,0,alternate,nullptr,false),
                    "paired auxiliary pass skipped");
            consume(source.data(),frame.data());
            const unsigned expected=pass_mask & (alternate?2u:5u);
            for(unsigned i=0;i<3;++i)
                require(bool(field<std::uint32_t>(submeshes.data(),0x400*i+0x20)&0x20000)==bool(expected&(1u<<i)),
                        "stock garment leaked or a pass-hidden part was restored");
        }
    }
    std::printf("PASS: %u body equipment mask, native-consumer, restoration, ownership and cache checks.\n",checks);
}
