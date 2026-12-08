#include "../src/native_expression_selector.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <future>
#include <optional>

static unsigned checks=0;
static void require(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
template<class T> static void put(std::uintptr_t address,const T &value)
{std::memcpy(reinterpret_cast<void *>(address),&value,sizeof(value));}
template<class T> static T get(std::uintptr_t address)
{T out{};std::memcpy(&out,reinterpret_cast<void *>(address),sizeof(out));return out;}
namespace native_expression
{
struct TestAccess
{
    static void apply(Runtime &r,Runtime::Apply f){r.apply_=f;}
    static void epoch(Runtime &r,std::uint64_t n){r.state_.epoch=n;}
};
}
namespace ne=native_expression;
struct Fixture
{
    std::uintptr_t base=0;
    std::array<std::uint8_t,0x500> config{};
    std::array<std::uint8_t,0x80> resource{};
    std::array<std::uint8_t,0x200> player{},level_manager{};
    std::array<std::uint8_t,0x300> clocks{};
    std::array<std::uint8_t,0x20> handle{},layer_entry{};
    std::array<std::uint8_t,0x80> animation{},layer{};
    std::array<std::uint32_t,22> table{};
    ne::Runtime runtime;
    unsigned callbacks=0,apply_calls=0;int callback_saw=-1;
    bool cancel_in_callback=false,retire_in_callback=false,barrier_finished=false,fail_none=false;
    std::promise<void> *overlap_enter=nullptr;
    std::future<void> *cancel_completed=nullptr;
    std::atomic<bool> *new_custom_pending=nullptr;
    std::promise<void> *pause_barrier=nullptr;
    std::future<void> *finish_barrier=nullptr;
    static inline Fixture *current=nullptr;
    template<class T>static std::uintptr_t ptr(T &x){return reinterpret_cast<std::uintptr_t>(x.data());}
    static void barrier()
    {
        auto &f=*current;++f.callbacks;f.callback_saw=f.index();
        if(f.pause_barrier){f.pause_barrier->set_value();f.finish_barrier->wait();}
        // Taking a UI snapshot/cancelling here proves no selector lock spans
        // the host's facial consumer/capture release barrier.
        static_cast<void>(f.runtime.snapshot());
        if(f.cancel_in_callback)f.runtime.cancel();
        if(f.retire_in_callback)put(f.base+ne::layout::player+8,std::uint32_t{99});
        if(f.overlap_enter)
        {
            require(f.runtime.snapshot().pending,"accepted native action remains pending while facial barrier runs");
            f.overlap_enter->set_value();
            require(f.cancel_completed->wait_for(std::chrono::milliseconds(30))==std::future_status::timeout,
                "UI cancellation waits for earlier facial-release callback");
            f.new_custom_pending->store(false); // Same ordering as expression.release clearing its queue.
        }
        f.barrier_finished=true;
    }
    static void apply_none()
    {
        auto &f=*current;++f.apply_calls;
        require(f.index()==0&&f.barrier_finished,"None invoked only after selector and host barrier");
        if(f.fail_none)return;
        put(ptr(f.layer)+0x28,std::array<std::uint8_t,16>{});put(ptr(f.layer)+0x3D,std::uint8_t{1});
    }
    Fixture()
    {
        current=this;
        base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,native_photo_camera::layout::image_size,
            MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        require(base!=0,"private image allocation");
        for(const auto &guard:ne::layout::guards)
            std::memcpy(reinterpret_cast<void *>(base+guard.rva),guard.bytes.data(),guard.size);
        for(const auto &guard:ne::layout::guards)
        {
            DWORD old=0;require(VirtualProtect(reinterpret_cast<void *>((base+guard.rva)&~std::uintptr_t{4095}),
                4096,PAGE_EXECUTE_READ,&old)!=0,"private source code page executable");
        }
        FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(base),native_photo_camera::layout::image_size);
        put(base+ne::layout::config,native_photo_camera::AssetReference{ptr(config),ptr(resource),3,1});
        put(ptr(resource)+0x58,std::uint32_t{3});
        put(ptr(config)+0x46C,std::uint32_t{0x87EA5D8D});put(ptr(config)+0x470,std::uint32_t{11});
        put(ptr(config)+0x478,ptr(table));
        for(std::size_t i=0;i<std::size(ne::choices);++i)
        {table[2*i]=ne::choices[i].label_hash;table[2*i+1]=static_cast<std::uint32_t>(ne::choices[i].frame);}
        put(base+ne::layout::player,ptr(handle));put(base+ne::layout::player+8,std::uint32_t{7});
        put(ptr(handle)+8,ptr(player));put(ptr(player),base+0x2A4BFE8);
        put(ptr(player)+0xA8,ptr(handle));put(ptr(player)+0xBC,std::uint32_t{7});
        put(ptr(player)+0x170,std::uint32_t{0x3F334972});put(ptr(player)+0x1A0,ptr(animation));
        put(ptr(animation)+0x28,std::uint32_t{1});put(ptr(animation)+0x30,ptr(layer_entry));
        put(ptr(layer_entry),std::uint32_t{0x92D9442C});put(ptr(layer_entry)+8,ptr(layer));
        put(ptr(layer_entry)+0x14,std::uint8_t{1});
        put(base+native_photo_camera::layout::level_manager,ptr(level_manager));
        put(ptr(level_manager)+0x170,ptr(config));put(ptr(level_manager)+0x178,std::int32_t{4});
        put(base+0x37E0250,ptr(clocks));put(base+0x3FE1088,ptr(clocks));put(ptr(clocks),base+0x28FB968);
        for(unsigned i=0;i<3;++i)put(ptr(clocks)+0xA0+i*0x70,std::int16_t{2});
        put(base+native_photo_camera::layout::active,std::uint8_t{1});
        put(base+ne::layout::selected+4,std::uint32_t{0xDEADBEEF});
        require(runtime.initialize(base,native_photo_camera::layout::image_size,true,&barrier),"supported module initializes");
        ne::TestAccess::apply(runtime,&apply_none);
    }
    ~Fixture(){VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);}
    int index()const{return get<std::int32_t>(base+ne::layout::selected);}
    void native_index(int index){put(base+ne::layout::selected,static_cast<std::int32_t>(index));}
    void normal_update()
    {
        // Original-function behavior is proved separately by the original-code
        // Python fixture; here this explicit boundary verifies host ordering.
        if(index())put(ptr(layer)+0x28,std::array<float,4>{1,1,0,0});
        else {put(ptr(layer)+0x28,std::array<float,4>{});put(ptr(layer)+0x3D,std::uint8_t{1});}
        runtime.after_original();
    }
    void observe(){runtime.synchronize_before_original();normal_update();}
    void select(int i)
    {require(runtime.request(i,runtime.snapshot().epoch),"valid native choice queued");runtime.synchronize_before_original();normal_update();}
};

int main()
{
    std::optional<native_photo_callback::Scope> callback(std::in_place,native_photo_callback::Kind::update);
    Fixture f;
    require(!f.runtime.snapshot().available,"no availability before owning-thread observation");
    require(!f.runtime.request(1,0),"unobserved session rejects UI intent");
    f.observe();auto state=f.runtime.snapshot();const auto epoch=state.epoch;
    require(state.initialized&&state.available&&epoch&&state.current_index==0,"coherent initial native session");
    const auto player_before=f.player;
    const auto clock_before=f.clocks;
    const auto config_before=f.config;
    for(int index=0;index<11;++index)
    {
        const int old=f.index();const auto calls=f.callbacks;
        bool accepted=false;std::thread ui([&]{accepted=f.runtime.request(index,epoch);});ui.join();
        require(accepted&&f.runtime.snapshot().pending&&f.index()==old,"render request only queues, native int unchanged");
        require(!f.runtime.request(-1,epoch)&&!f.runtime.request(11,epoch)&&
            !f.runtime.request(std::numeric_limits<int>::min(),epoch)&&
            !f.runtime.request(std::numeric_limits<int>::max(),epoch),"both signed bounds rejected without replacing intent");
        f.barrier_finished=false;f.runtime.synchronize_before_original();
        require(f.callbacks==calls+1&&f.callback_saw==old&&f.index()==index,"barrier completes before exact native setter");
        require(f.apply_calls==0,"nonzero normal update not called a second time by bridge");
        f.normal_update();state=f.runtime.snapshot();
        require(state.current_index==index&&state.owns_choice==(index!=0)&&!state.pending,"actual original result published");
        require(get<std::uint32_t>(f.base+ne::layout::selected+4)==0xDEADBEEF,"adjacent high32 bits preserved");
    }
    require(f.player==player_before&&f.clocks==clock_before&&f.config==config_before,"no body/clock/config payload writes");
    require(!f.runtime.request(1,epoch+1),"wrong epoch rejected");
    f.cancel_in_callback=true;require(f.runtime.request(3,epoch),"queue before simultaneous UI cancel");
    const auto old=f.index();f.runtime.synchronize_before_original();
    require(f.index()==old&&!f.runtime.snapshot().pending,"callback reentry cancellation vetoes native write");
    f.cancel_in_callback=false;f.observe();
    {
        std::promise<void> entered,completed;
        auto enter=entered.get_future();auto done=completed.get_future();std::atomic<bool> custom{false};
        f.overlap_enter=&entered;f.cancel_completed=&done;f.new_custom_pending=&custom;
        require(f.runtime.request(3,f.runtime.snapshot().epoch),"queue native selection before concurrent custom request");
        std::thread ui([&]{enter.wait();f.runtime.cancel();custom.store(true);completed.set_value();});
        f.runtime.synchronize_before_original();ui.join();
        require(custom.load(),"later custom request survives previous native before-change callback");
        f.overlap_enter=nullptr;f.cancel_completed=nullptr;f.new_custom_pending=nullptr;
        f.normal_update();
    }
    f.select(4);const auto callbacks=f.callbacks;
    f.native_index(8);f.runtime.after_original();
    require(!f.runtime.snapshot().owns_choice&&f.runtime.snapshot().status==ne::Status::external_change,
        "external native menu change relinquishes bridge ownership");
    require(f.runtime.release()&&f.index()==8&&f.callbacks==callbacks,"release preserves unrelated native menu selection");
    f.observe();f.select(5);f.barrier_finished=false;
    require(f.runtime.release()&&f.index()==0&&f.apply_calls==1,"Space/exit release synchronously deactivates owned native layer");
    require(get<std::array<float,4>>(Fixture::ptr(f.layer)+0x28)==std::array<float,4>{},"native layer inactive before release returns");
    require(!f.runtime.snapshot().available&&!f.runtime.snapshot().pending&&!f.runtime.request(6,epoch),"release retires old UI epoch");
    f.observe();const auto next=f.runtime.snapshot().epoch;require(next>epoch,"new frozen session has fresh monotonic token");
    f.select(2);f.fail_none=true;
    require(!f.runtime.release()&&f.runtime.snapshot().owns_choice&&f.index()==0,
        "unconfirmed native deactivation retains owned zero-index cleanup obligation");
    require(!f.runtime.release()&&f.runtime.snapshot().owns_choice,
        "retry cannot mistake own None write for external ownership and resume early");
    f.fail_none=false;require(f.runtime.release(),"verified native deactivation clears retry obligation");f.observe();
    f.select(6);f.native_index(9);const auto apply_count=f.apply_calls;
    require(f.runtime.release()&&f.index()==9&&f.apply_calls==apply_count,"release rechecks an external change not yet published");
    f.observe();f.select(2);
    require(f.runtime.request(3,f.runtime.snapshot().epoch),"queue before native reset");
    f.runtime.synchronize_before_original();f.native_index(0);f.normal_update();
    require(!f.runtime.snapshot().owns_choice&&f.runtime.snapshot().current_index==0,"same-update native Reset wins");
    const auto changed_epoch=f.runtime.snapshot().epoch;
    require(f.runtime.request(2,changed_epoch),"queue before configuration mutation");
    f.table[3]=99;const auto before_bad=f.callbacks;f.runtime.synchronize_before_original();
    require(f.index()==0&&f.callbacks==before_bad&&!f.runtime.snapshot().available,"invalid native frame rejected before release or setter");
    f.table[3]=0;f.observe();require(f.runtime.snapshot().epoch!=changed_epoch,"valid repaired config gets new session");
    for(std::size_t i=0;i<11;++i)
    {
        require(f.runtime.request(1,f.runtime.snapshot().epoch),"queue before label-table corruption");
        f.table[i*2]^=1;f.runtime.synchronize_before_original();
        require(f.index()==0&&!f.runtime.snapshot().available,"every native label hash is guarded");
        f.table[i*2]^=1;f.observe();
    }
    for(std::uint32_t count:{0u,1u,10u,12u,64u,std::numeric_limits<std::uint32_t>::max()})
    {
        require(f.runtime.request(1,f.runtime.snapshot().epoch),"queue before native count corruption");
        put(Fixture::ptr(f.config)+0x470,count);f.runtime.synchronize_before_original();
        require(f.index()==0&&!f.runtime.snapshot().available,"changed native count rejected before table indexing");
        put(Fixture::ptr(f.config)+0x470,std::uint32_t{11});f.observe();
    }
    require(f.runtime.request(1,f.runtime.snapshot().epoch),"queue before actor generation changes");
    f.retire_in_callback=true;f.runtime.synchronize_before_original();
    require(f.index()==0,"identity revalidated after callback before native mutation");
    f.retire_in_callback=false;put(f.base+ne::layout::player+8,std::uint32_t{7});f.observe();
    require(f.runtime.request(2,f.runtime.snapshot().epoch),"queue before unexpected thaw");
    put(Fixture::ptr(f.clocks)+0x80,0.016f);f.runtime.synchronize_before_original();
    require(f.index()==0&&!f.runtime.snapshot().available&&!f.runtime.snapshot().pending,"thaw cancels intent before native write");
    put(Fixture::ptr(f.clocks)+0x80,0.0f);f.observe();require(f.index()==0,"old intent does not replay after pause");
    {
        require(f.runtime.request(3,f.runtime.snapshot().epoch),"queue before selected global becomes unwritable");
        DWORD previous=0;const auto data_page=(f.base+ne::layout::selected)&~std::uintptr_t{4095};
        require(VirtualProtect(reinterpret_cast<void *>(data_page),4096,PAGE_READONLY,&previous)!=0,"private data page read-only");
        f.runtime.synchronize_before_original();require(f.index()==0,"unwritable selector rejected before native setter");
        require(VirtualProtect(reinterpret_cast<void *>(data_page),4096,previous,&previous)!=0,"private data page restored");
        f.normal_update();
    }
    f.select(1);bool foreign_result=true;
    std::thread foreign([&]{foreign_result=f.runtime.release();f.runtime.synchronize_before_original();});foreign.join();
    require(!foreign_result&&f.index()==1&&f.runtime.snapshot().owns_choice,"non-owner thread cannot call native setters or release");
    require(f.runtime.release(),"correct owner can still release after foreign rejection");
    f.observe();f.select(3);
    const auto before_migration=f.apply_calls;
    callback.reset();
    std::thread migrated([&]
    {
        native_photo_callback::Scope native_callback(native_photo_callback::Kind::update);
        require(bool(native_callback),"next native worker acquires short callback scope");
        require(f.runtime.release()&&f.index()==0&&!f.runtime.snapshot().owns_choice,
            "different scheduled Photo worker synchronously releases owned native layer");
        require(f.apply_calls==before_migration+1,"migration performs original None exactly once");
        require(f.runtime.release(),"different scheduled worker permits empty release without a native call");
        f.observe();f.select(4);
    });migrated.join();
    callback.emplace(native_photo_callback::Kind::update);
    require(f.runtime.release()&&f.index()==0,"returning native worker can release later selection");
    bool contended_authorized=true,contended_release=true;
    std::thread contended([&]
    {
        native_photo_callback::Scope native_callback(native_photo_callback::Kind::exit);
        contended_authorized=bool(native_callback);
        contended_release=f.runtime.release();
    });contended.join();
    require(!contended_authorized&&!contended_release,"overlapping callback cannot borrow native mutation authorization");
    f.observe();f.select(2);
    const auto before_forced=f.apply_calls;
    std::promise<void> barrier_entered,continue_barrier;
    auto finish_barrier=continue_barrier.get_future();
    f.pause_barrier=&barrier_entered;f.finish_barrier=&finish_barrier;
    callback.reset();
    bool interrupted_release=true;
    std::thread interrupted([&]
    {native_photo_callback::Scope update(native_photo_callback::Kind::update);interrupted_release=f.runtime.release();});
    barrier_entered.get_future().wait();
    {
        native_photo_callback::ExitFence fence;
        // This is the native teardown boundary. No selector native Action is
        // in flight while the earlier callback waits for a facial consumer.
        require(f.index()==2&&f.apply_calls==before_forced,"forced exit drains no native work while selector waits at its barrier");
        continue_barrier.set_value();interrupted.join();
        require(!interrupted_release&&f.index()==2&&f.apply_calls==before_forced,
            "revoked preflight cannot call None or write a selector after teardown begins");
    }
    f.pause_barrier=nullptr;f.finish_barrier=nullptr;
    callback.emplace(native_photo_callback::Kind::update);
    require(f.runtime.release()&&f.index()==0,"later authorized retry can finish retained release after a cancelled exit fixture");
    f.observe();f.select(7);put(Fixture::ptr(f.level_manager)+0x178,std::int32_t{5});
    require(!f.runtime.release()&&f.index()==7,"departed level is never written during release");
    f.native_index(0);f.observe();
    put(f.base+native_photo_camera::layout::active,std::uint8_t{0});f.runtime.synchronize_before_original();f.runtime.after_original();
    require(!f.runtime.snapshot().available&&!f.runtime.snapshot().pending,"ordinary inactive Photo path retires state");
    put(f.base+native_photo_camera::layout::active,std::uint8_t{1});f.observe();
    ne::TestAccess::epoch(f.runtime,std::numeric_limits<std::uint64_t>::max());
    f.runtime.release();f.observe();require(!f.runtime.snapshot().available,"session counter exhaustion fails closed");
    {
        ne::Runtime wrong_hash,wrong_size,wrong_bytes,wrong_permissions;
        require(!wrong_hash.initialize(f.base,native_photo_camera::layout::image_size,false,&Fixture::barrier),"host hash required");
        require(!wrong_size.initialize(f.base,native_photo_camera::layout::image_size-1,true,&Fixture::barrier),"exact image size required");
        DWORD old_protection=0;const auto page=(f.base+ne::layout::getter)&~std::uintptr_t{4095};
        require(VirtualProtect(reinterpret_cast<void *>(page),4096,PAGE_READWRITE,&old_protection)!=0,"fixture code protection changed");
        require(!wrong_permissions.initialize(f.base,native_photo_camera::layout::image_size,true,&Fixture::barrier),"nonexecutable native method rejected");
        *reinterpret_cast<std::uint8_t *>(f.base+ne::layout::getter)^=1;
        require(VirtualProtect(reinterpret_cast<void *>(page),4096,PAGE_EXECUTE_READ,&old_protection)!=0,"fixture execute permission restored");
        require(!wrong_bytes.initialize(f.base,native_photo_camera::layout::image_size,true,&Fixture::barrier),"changed original accessor rejected");
    }
    std::printf("Native expression selector: %u checks PASS\n",checks);
}
