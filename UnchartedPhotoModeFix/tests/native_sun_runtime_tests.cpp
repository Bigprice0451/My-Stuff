#include "../src/native_sun_runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>

static unsigned checks=0;
static void require(bool value,const char *message)
{
    ++checks;
    if (!value) { std::fprintf(stderr,"FAIL: %s\n",message); std::exit(1); }
}
template<class T> static void put(std::uintptr_t address,const T &value)
{ std::memcpy(reinterpret_cast<void *>(address),&value,sizeof(value)); }
template<class T> static T get(std::uintptr_t address)
{ T value{}; std::memcpy(&value,reinterpret_cast<void *>(address),sizeof(value)); return value; }
static bool close(float a,float b) { return std::fabs(a-b)<0.0001f; }

int main()
{
    namespace camera=native_photo_camera;
    namespace sun=native_sun;
    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,camera::layout::image_size,
        MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(base!=0,"isolated image allocated");
    std::array<std::uint8_t,0x200> manager{},level{},resource{};
    std::array<std::uint8_t,0x700> config{};
    std::array<char,256> name{};
    std::strcpy(name.data(),"rgn-world-rural-intro-1");
    const auto ptr=[](auto &x) { return reinterpret_cast<std::uintptr_t>(x.data()); };
    for (const auto &guard:camera::layout::guards)
        std::memcpy(reinterpret_cast<void *>(base+guard.rva),guard.bytes.data(),guard.size);
    for (const auto &guard:sun::layout::guards)
        std::memcpy(reinterpret_cast<void *>(base+guard.rva),guard.bytes.data(),guard.size);
    put(base+camera::layout::photo,base+0x2A044D0);
    put(base+camera::layout::level_manager,ptr(manager));
    put(ptr(manager)+0x170,ptr(level)); put(ptr(manager)+0x178,std::int32_t{0});
    put(ptr(level),ptr(name)); put(ptr(level)+8,std::uint32_t{0x7A049211});
    put(base+camera::layout::active,std::uint8_t{1});
    put(base+camera::layout::fov,camera::SmoothValue{85,85,90,0});
    put(base+camera::layout::roll,camera::SmoothValue{});
    put(base+camera::layout::projection_fov,85.0f);
    put(base+camera::layout::config_ref,camera::AssetReference{ptr(config),ptr(resource),3,0x9353ED16});
    put(ptr(resource)+0x58,std::uint32_t{3});
    put(ptr(config)+0x5F4,20.0f); put(ptr(config)+0x5F8,100.0f);
    put(ptr(config)+0x604,-90.0f); put(ptr(config)+0x608,90.0f);
    put(base+camera::layout::photo+0x85,std::uint8_t{1});
    put(base+camera::layout::photo+0x96,std::uint8_t{1});
    const sun::Direction original{0,-0.5f,0.8660254f,0.5f};
    const sun::Direction edited{1,2,3,4};
    const sun::SmoothValue entry_yaw{10,11,12,13},entry_pitch{20,21,22,23};
    put(base+sun::layout::yaw,entry_yaw); put(base+sun::layout::pitch,entry_pitch);
    put(base+sun::layout::original_direction,original);
    put(base+sun::layout::edited_direction,edited);
    put(base+sun::layout::modified,std::uint8_t{0});
    put(base+0x37ED400,sun::Direction{9,8,7,6}); // renderer/config must remain untouched
    put(base+sun::layout::yaw+16,std::uint32_t{0xCAFEBABE}); // native UI index
    put(base+sun::layout::pitch+16,std::uint32_t{0xCAFE1234});
    const auto initial=get<std::array<std::uint8_t,88>>(base+sun::layout::yaw);
    sun::Runtime runtime;
    require(!runtime.initialize(base,camera::layout::image_size,false),"host SHA required");
    require(!runtime.initialize(base,camera::layout::image_size-1,true),"wrong size rejected");
    require(runtime.initialize(base,camera::layout::image_size,true),"verified synthetic adapter initialized");
    require(!runtime.snapshot().available,"no UI before native observation");
    runtime.synchronize_after_original();
    auto state=runtime.snapshot(); const auto first_epoch=state.epoch;
    require(state.available && !state.enabled && first_epoch!=0,"native Photo publishes available session");
    require(close(state.yaw_degrees,0) && close(state.pitch_degrees,30),"disabled override displays original direction, not stale tracks");
    require(state.minimum_yaw==-180 && state.maximum_yaw==180 && state.maximum_pitch==90,"exact native clamp ranges");
    require(runtime.request_yaw(45,state.epoch),"queue azimuth");
    require(runtime.request_pitch(60,state.epoch),"queue altitude without losing azimuth");
    require(runtime.snapshot().yaw_degrees==45 && runtime.snapshot().pitch_degrees==60,"UI request coalescing preserves both values");
    require(initial==get<std::array<std::uint8_t,88>>(base+sun::layout::yaw),"requests perform no native writes");
    require(!runtime.request_yaw(std::numeric_limits<float>::quiet_NaN(),state.epoch),"NaN rejected");
    require(!runtime.request_pitch(91,state.epoch),"above native altitude rejected");
    require(!runtime.request_yaw(181,state.epoch),"above native azimuth rejected");
    require(!runtime.request_yaw(20,state.epoch+1),"stale/wrong epoch rejected");
    runtime.synchronize_before_original();
    require(get<sun::SmoothValue>(base+sun::layout::yaw)==sun::SmoothValue{45,45,12,0},"azimuth snaps current/target, preserves native default");
    require(get<sun::SmoothValue>(base+sun::layout::pitch)==sun::SmoothValue{60,60,22,0},"altitude snaps current/target, clears velocity");
    require(get<std::uint8_t>(base+sun::layout::modified)==1,"native Photo override flag set");
    require(get<sun::Direction>(base+sun::layout::original_direction)==original,"original sun direction immutable");
    require(get<sun::Direction>(base+sun::layout::edited_direction)==edited,"adapter leaves edited vector to original native update");
    require(get<sun::Direction>(base+0x37ED400)==sun::Direction{9,8,7,6},"no global light/config writes");
    require(get<std::uint32_t>(base+sun::layout::yaw+16)==0xCAFEBABE &&
        get<std::uint32_t>(base+sun::layout::pitch+16)==0xCAFE1234,"native UI indices untouched");
    runtime.synchronize_after_original();
    require(runtime.snapshot().enabled && runtime.snapshot().status==sun::Status::applied,"applied controls observed after original");
    require(runtime.request_reset(first_epoch),"queue exact original reset");
    runtime.synchronize_before_original(); runtime.synchronize_after_original();
    require(!runtime.snapshot().enabled && runtime.snapshot().status==sun::Status::reset,"reset disables override");
    require(get<sun::Direction>(base+sun::layout::edited_direction)==original,"reset copies all four original components exactly");
    const auto reset_yaw=get<sun::SmoothValue>(base+sun::layout::yaw);
    const auto reset_pitch=get<sun::SmoothValue>(base+sun::layout::pitch);
    require(close(reset_yaw.current,0) && close(reset_pitch.current,30) &&
        reset_yaw.current==reset_yaw.entry_default && reset_pitch.current==reset_pitch.entry_default,
        "reset matches native reset's three smooth-value fields");
    require(runtime.request_reset(first_epoch) && runtime.request_yaw(-100,first_epoch),"slider can supersede queued reset");
    require(close(runtime.snapshot().pitch_degrees,30),"superseding reset preserves original other axis");
    runtime.synchronize_before_original();
    require(runtime.release_before_photo_exit(),"exit-only release succeeds while same Photo session alive");
    require(initial==get<std::array<std::uint8_t,88>>(base+sun::layout::yaw),"exit restores all owned entry controls byte-for-byte");
    require(!runtime.snapshot().available && !runtime.request_yaw(0,first_epoch),"exit invalidates UI and old requests");
    runtime.synchronize_after_original(); state=runtime.snapshot();
    require(state.epoch>first_epoch,"re-entry receives fresh epoch");
    require(runtime.request_yaw(22,state.epoch),"queue before level transition");
    put(ptr(manager)+0x178,std::int32_t{1});
    runtime.synchronize_before_original();
    require(initial==get<std::array<std::uint8_t,88>>(base+sun::layout::yaw),"level transition discards queued operation");
    require(runtime.snapshot().epoch!=state.epoch,"stage transition invalidates session token");
    state=runtime.snapshot();
    require(runtime.request_yaw(10,state.epoch),"queue before Photo exit");
    put(base+camera::layout::active,std::uint8_t{0});runtime.synchronize_before_original();
    require(!runtime.snapshot().available && initial==get<std::array<std::uint8_t,88>>(base+sun::layout::yaw),"inactive Photo changes no native memory");
    put(base+camera::layout::active,std::uint8_t{1});runtime.synchronize_after_original();state=runtime.snapshot();
    DWORD old=0,ignored=0;
    const auto page=(base+sun::layout::yaw)&~std::uintptr_t{4095};
    require(VirtualProtect(reinterpret_cast<void *>(page),4096,PAGE_READONLY,&old)!=0,"protect isolated control page");
    require(runtime.request_yaw(60,state.epoch),"queue validates values independently of writable page");
    runtime.synchronize_before_original();
    require(runtime.snapshot().status==sun::Status::write_blocked,"write preflight failure published");
    require(initial==get<std::array<std::uint8_t,88>>(base+sun::layout::yaw),"failed preflight makes no partial writes");
    VirtualProtect(reinterpret_cast<void *>(page),4096,old,&ignored);
    put(ptr(resource)+0x58,std::uint32_t{4});runtime.synchronize_after_original();
    require(!runtime.snapshot().available,"stale config generation disables control");
    put(ptr(resource)+0x58,std::uint32_t{3});
    put(base+sun::layout::original_direction,sun::Direction{});runtime.synchronize_after_original();
    require(!runtime.snapshot().available,"zero/missing original sun rejected");
    put(base+sun::layout::original_direction,original);runtime.synchronize_after_original();state=runtime.snapshot();
    // Exercise simultaneous copied snapshots and requests without native writes
    // from the UI thread; only the main fixture thread synchronizes.
    std::thread ui([&]{ for (int i=0;i<1000;++i) runtime.request_yaw(float(i%180),state.epoch); });
    for (int i=0;i<100;++i) { runtime.synchronize_before_original(); runtime.synchronize_after_original(); }
    ui.join();runtime.synchronize_before_original();runtime.synchronize_after_original();
    require(runtime.snapshot().yaw_degrees==99,"UI/game mailbox remains coherent under concurrent requests");
    require(runtime.release_before_photo_exit(),"final exit restores entry after concurrent requests");
    put(ptr(config)+0x604,-180.0399932861328f); put(ptr(config)+0x608,180.0399932861328f);
    runtime.synchronize_after_original();state=runtime.snapshot();
    require(state.available && state.maximum_yaw==360.0799865722656f &&
        state.minimum_yaw==-360.0799865722656f,"actual shipping native limits accepted without rounding");
    require(runtime.request_yaw(state.maximum_yaw,state.epoch),"native slightly-above-360 endpoint accepted");
    require(!runtime.request_yaw(state.maximum_yaw+0.01f,state.epoch),"values beyond exact configured limit rejected");
    runtime.synchronize_before_original();
    require(runtime.release_before_photo_exit(),"exit restores after shipping-limit endpoint");
    for (const auto &guard:sun::layout::guards)
    {
        auto *byte=reinterpret_cast<std::uint8_t *>(base+guard.rva);
        *byte^=1;
        require(!runtime.initialize(base,camera::layout::image_size,true),"every changed native instruction guard rejects initialization");
        *byte^=1;
    }
    require(!runtime.snapshot().available,"failed initialization leaves adapter unavailable");
    VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
    std::printf("Native sun: %u isolated runtime checks passed\n",checks);
}
