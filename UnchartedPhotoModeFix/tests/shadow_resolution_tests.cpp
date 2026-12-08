#include "../src/native_shadow_resolution.hpp"
#include <cstdio>
#include <cstdlib>
#include <bit>
#include <vector>
#include <span>
extern "C" void shadow_resolution_fixture(void *,const float *,void *);
extern "C" void shadow_culling_fixture(void *,const void *,void *);
extern "C" void shadow_character_fixture(void *,std::uint64_t,void *,void *,std::uint64_t=108);
static unsigned checks=0;
static void require(bool ok,const char *why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
int main(int argc,char **argv) {
    using native_shadow_resolution::Runtime;
    const bool u4=argc>1&&std::strcmp(argv[argc-1],"u4")==0;
    if(u4)--argc;
    const auto target=u4?supported_game::Target::uncharted4:supported_game::Target::lost_legacy;
    const auto layout=u4?Runtime::uncharted4_layout():Runtime::lost_legacy_layout();
    std::vector<std::uintptr_t> casters(layout.casters.begin(),layout.casters.begin()+layout.caster_count);
    std::vector<std::uintptr_t> sites{layout.site};
    sites.insert(sites.end(),casters.begin(),casters.end());
    sites.insert(sites.end(),layout.characters.begin(),layout.characters.end());
    constexpr std::size_t image_size=0x1B00000;
    auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,image_size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    require(base!=0,"private fixture allocation");
    for(const auto &guard:std::span(layout.guards,layout.guard_count))std::memcpy(reinterpret_cast<void *>(base+guard.rva),guard.bytes.data(),guard.size);
    Runtime runtime;
    runtime.request(true);
    runtime.request_character(true);
    require(!native_shadow_resolution_enabled,"saved request cannot arm unvalidated code");
    require(!native_character_shadows_enabled,"saved character request cannot arm unvalidated code");
    require(!runtime.install(base,false,target),"unverified host rejected");
    if(argc>1&&std::strcmp(argv[1],"conflict")==0) {
        require(MH_Initialize()==MH_OK,"initialize conflicting hook fixture");
        auto *conflict=reinterpret_cast<void *>(base+layout.characters[2]);
        void *original=nullptr;
        require(MH_CreateHook(conflict,reinterpret_cast<void *>(&native_shadow_culling_hook_2),&original)==MH_OK,"prepare existing final hook");
        require(!runtime.install(base,true,target)&&!runtime.ready()&&!native_shadow_resolution_enabled&&!native_character_shadows_enabled,"partial installation fails closed");
        for(auto rva:std::span(sites.data(),sites.size()-1))
            require(MH_RemoveHook(reinterpret_cast<void *>(base+rva))==MH_ERROR_NOT_CREATED,"partial hooks rolled back");
        require(MH_RemoveHook(conflict)==MH_OK,"pre-existing hook left intact");
        VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
        std::printf("Shadow installation rollback: %u checks passed\n",checks);return 0;
    }
    if(argc>1) {
        auto index=std::strtoul(argv[1],nullptr,10);
        require(index<layout.guard_count,"guard index");
        auto *byte=reinterpret_cast<std::uint8_t *>(base+layout.guards[index].rva);*byte^=1;
        require(!runtime.install(base,true,target)&&!runtime.ready()&&!native_shadow_resolution_enabled&&!native_character_shadows_enabled,"changed native contract rejected without enabling override");
        VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
        std::printf("Shadow guard %lu: %u checks passed\n",index,checks);return 0;
    }
    require(runtime.install(base,true,target)&&runtime.ready(),"real MinHook installs immediately after native conversion");
    require(native_shadow_resolution_enabled==1,"saved request applied after installation");
    require(native_character_shadows_enabled==1,"saved character request applied after installation");
    require(!runtime.install(base,true,target),"duplicate installation rejected");
    // End both native TEST/JZ branches in this private fixture. This also
    // exercises the relocated conditional jump inside the real trampoline.
    *reinterpret_cast<std::uint8_t *>(base+layout.site+6)=0xC3;
    *reinterpret_cast<std::uint8_t *>(base+layout.site+0x1B)=0xC3;
    // Keep the native size MOV/CMP, budget LEA/store and ambient store.
    *reinterpret_cast<std::uint8_t *>(base+layout.characters[0]+7)=0xC3;
    *reinterpret_cast<std::uint8_t *>(base+layout.characters[1]+8)=0xC3;
    *reinterpret_cast<std::uint8_t *>(base+layout.characters[2]+7)=0xC3;
    // Both sides of each real native JE record the selected path, preserving
    // every register and the comparison flags for the assembly fixture.
    for(auto rva:casters) {
        std::int32_t displacement=0;
        std::memcpy(&displacement,reinterpret_cast<void *>(base+rva+9),4);
        for(int skip:{0,1}) {
            std::uint8_t body[]{0x41,0xC7,0x84,0x24,0xA0,0,0,0,static_cast<std::uint8_t>(skip),0,0,0,0xC3};
            std::memcpy(reinterpret_cast<void *>(base+rva+13+(skip?displacement:0)),body,sizeof(body));
        }
    }
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(base),image_size);
    struct Report {
        std::int64_t result=0;std::uint64_t flags=0;
        std::array<std::uint64_t,6> gpr{};
        std::array<std::array<std::uint32_t,4>,6> simd{};
        std::uint32_t skip_distance=2;
    };
    const std::array<std::uint32_t,4> sentinel{0x89abcdef,0x01234567,0x76543210,0xfedcba98};
    for(bool enabled:{false,true,false}) {
        runtime.request(enabled);
        for(float scene:{0.f,64.f,512.f,1280.f,1536.f,2048.f}) {
            const float inputs[]{scene,2048.f};Report report;
            shadow_resolution_fixture(reinterpret_cast<void *>(base+layout.site),inputs,&report);
            require(report.result==(enabled?2048:static_cast<std::int64_t>(scene)),"on uses maximum; off preserves scene allocation including auto zero");
            require((report.flags&1)==0&&((report.flags&0x40)!=0)==(report.result==0),"native TEST flags and zero fallback preserved");
            require(report.gpr==std::array<std::uint64_t,6>{101,102,108,109,110,111},"all volatile GPRs except intended RAX preserved");
            for(unsigned i=0;i<6;++i) {
                auto expected=sentinel;
                if(i==2||i==3)expected={std::bit_cast<std::uint32_t>(inputs[i-2]),0,0,0};
                require(report.simd[i]==expected,"all SIMD inputs preserved");
            }
        }
    }
    std::array<std::uint8_t,0x300> properties{};
    for(bool enabled:{false,true,false}) {
        runtime.request(enabled);
        for(std::uint8_t native_enabled:{0,1}) {
            properties[0x2D4]=native_enabled;
            for(auto rva:casters) {
                Report report;
                shadow_culling_fixture(reinterpret_cast<void *>(base+rva),properties.data(),&report);
                const auto pointer=reinterpret_cast<std::uintptr_t>(properties.data());
                const bool skip=enabled||!native_enabled;
                require(static_cast<std::uintptr_t>(report.result)==pointer,"caster RAX preserved");
                require(report.gpr==std::array<std::uint64_t,6>{pointer,102,108,109,110,111},"all caster volatile registers preserved");
                require(report.skip_distance==skip,"only enabled override bypasses native caster distance check");
                require((report.flags&1)==0&&((report.flags&0x40)!=0)==skip,"native caster comparison flags preserved");
                for(auto vector:report.simd)require(vector==sentinel,"caster SIMD state preserved");
            }
        }
    }
    std::array<std::uint8_t,0x11600> frame{};
    for(bool environment:{false,true})for(bool character:{false,true,false}) {
        runtime.request(environment);runtime.request_character(character);
        require(native_shadow_resolution_enabled==environment&&native_character_shadows_enabled==character,"independent saved toggles");
        for(std::uint64_t value:{0ULL,1ULL,2ULL,1920ULL,3072ULL,4096ULL,0xA000000ULL,0x14000000ULL,0x20000000ULL}) {
            for(unsigned site=0;site<3;++site) {
                Report report;frame.fill(0xA5);
                shadow_character_fixture(reinterpret_cast<void *>(base+layout.characters[site]),value,&report,frame.data());
                const bool expanded=character||(u4&&environment);
                const auto expected_rcx=expanded?(site==0?4096ULL:site==1&&value==0x14000000ULL?0x20000000ULL:value):value;
                const auto expected_rax=site==0?4096ULL:site==2&&character?0ULL:value;
                require(report.result==static_cast<std::int64_t>(expected_rax),"native or overridden RAX");
                require(report.gpr==std::array<std::uint64_t,6>{expected_rcx,102,108,site==1?(u4?213ULL:217ULL):109ULL,110,111},"only intended character GPR outputs change");
                for(auto vector:report.simd)require(vector==sentinel,"character SIMD state preserved");
                if(site==0) {
                    require(((report.flags&1)!=0)==(expected_rcx<4096),"native Ultra comparison carry");
                    require(((report.flags&0x40)!=0)==(expected_rcx==4096),"native Ultra comparison zero");
                } else require((report.flags&1)!=0,"non-comparison hook preserves incoming flags");
                std::uint32_t ambient;std::uint64_t budget;
                std::memcpy(&ambient,frame.data()+(u4?0x114BC:0x1151C),4);std::memcpy(&budget,frame.data()+(u4?8:0),8);
                require(ambient==(site==2?static_cast<std::uint32_t>(expected_rax):0xA5A5A5A5u),"ambient frame publication only at its owned store");
                require(budget==(site==1?expected_rcx:0xA5A5A5A5A5A5A5A5ULL),"native budget store and no ambient overlap");
            }
        }
    }
    if(u4) {
        for(bool environment:{false,true})for(bool character:{false,true})
        for(std::uint64_t tier:{0ULL,0xA000000ULL,0x14000000ULL,0x20000000ULL})
        for(std::uint64_t chunk:{0ULL,0x17FFFFFULL,0x1800000ULL,0x8000000ULL,0x20000000ULL,0x30000000ULL}) {
            runtime.request(environment);runtime.request_character(character);
            Report report;frame.fill(0xA5);
            const bool known=tier==0xA000000ULL||tier==0x14000000ULL;
            const auto budget=(character||environment)&&tier==0x14000000ULL?0x20000000ULL:tier;
            const bool grow=known&&(environment||character)&&chunk>=0x1800000ULL&&chunk<budget;
            std::memcpy(frame.data()+0x18,&chunk,4);
            shadow_character_fixture(reinterpret_cast<void *>(base+layout.characters[1]),tier,&report,frame.data(),chunk);
            const auto local_limit=grow?budget:chunk;
            require(report.gpr==std::array<std::uint64_t,6>{budget,102,local_limit,213,110,111},"U4 finite budget and pool limit; unrelated registers preserved");
            std::uint32_t spill=0;std::memcpy(&spill,frame.data()+0x18,4);
            require(spill==local_limit,"U4 later downsize passes see the same pool limit");
            require(report.result==static_cast<std::int64_t>(tier)&&(report.flags&1),"U4 budget preserves RAX and incoming flags");
            for(auto vector:report.simd)require(vector==sentinel,"U4 pool correction preserves SIMD");
            // Exercise the native early comparisons with a representative
            // 256 MiB request. A previous 24 MiB chunk may now grow, while
            // the 160 MiB lower tier must still enter the downsize path.
            const std::uint64_t request=0x10000000ULL;
            const bool fits=request<=report.gpr[2]&&request<=report.gpr[0];
            require(fits==(request<=local_limit&&request<=budget),"both native allocation ceilings remain effective");
            if(chunk==0x1800000ULL&&known) {
                require(fits==((environment||character)&&tier==0x14000000ULL),"small prior chunk cannot silently cancel an Ultra override");
            }
        }
    }
    for(auto rva:sites) {
        require(MH_DisableHook(reinterpret_cast<void *>(base+rva))==MH_OK,"hook disable succeeds");
        require(MH_RemoveHook(reinterpret_cast<void *>(base+rva))==MH_OK,"hook removal succeeds");
    }
    VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
    std::printf("Shadow resolution: %u native detour and register preservation checks passed\n",checks);
}
