#include "native_cinematic_scene_fixture.hpp"
#include "../src/native_cinematic_audio.hpp"
#include <vector>
#include <thread>
#include <optional>
#include <future>

using namespace cinematic_scene_fixture;
using native_cinematic_audio::Plan;
using native_cinematic_audio::Runtime;
namespace
{
Memory *memory=nullptr;
bool is_frozen=true,fail_seek=false,fail_stop=false,fail_cleanup=false,fail_subtitle=false,fail_restore=false;
unsigned starts=0,activations=0,fail_start_at=0,fail_activate_at=0;
std::uint32_t next_id=0x10001;
void *current_context=reinterpret_cast<void *>(0x87654321);
bool fail_context=false;
void *get_context(){return current_context;}
void set_context(void *value)
{
    if(fail_context)return;
    current_context=value;
    memory->put(0xB00090,std::array<std::uintptr_t,2>{0x1234,reinterpret_cast<std::uintptr_t>(value)});
}
LPVOID WINAPI tls_value(DWORD index){return index==7?reinterpret_cast<void *>(0xB00000):nullptr;}
struct Event{char kind;std::uint32_t id;std::uint8_t command;};
std::vector<Event> events;
std::promise<void> *start_entered=nullptr;
std::future<void> *finish_start=nullptr;
std::promise<void> *activation_entered=nullptr;
std::future<void> *finish_activation=nullptr;
bool read_memory(std::uintptr_t at,void*out,std::size_t n){return (*memory)(at,out,n);}
bool write_memory(std::uintptr_t at,const void*source,std::size_t n)
{
    if(at==0xB00090&&fail_restore)return false;
    const auto *in=static_cast<const std::uint8_t *>(source);for(std::size_t i=0;i<n;++i)memory->bytes[at+i]=in[i];
    if(at==0xB00090&&n==16)std::memcpy(&current_context,in+8,8);
    return true;
}
template<class T>T value(std::uintptr_t at){T result{};require(read_memory(at,&result,sizeof(result)),"fixture field exists");return result;}
bool frozen(std::uintptr_t){return is_frozen;}
std::uint32_t native_queue(void*,std::uint32_t id,const void *command)
{
    const auto op=static_cast<const std::uint8_t *>(command)[3];events.push_back({'q',id,op});
    if(op==3&&++activations==fail_activate_at)return 0;
    if(op==3&&activations==1&&activation_entered)
    {activation_entered->set_value();finish_activation->wait();}
    if((op==10&&fail_seek)||(op==0&&(fail_stop||(fail_cleanup&&id>=0x10000))))return 0;
    return id;
}
std::uint32_t queue(std::uint32_t id,std::uint8_t op);
bool native_start(void *p,int track,std::uint32_t sound,float seconds,bool paused)
{
    const auto process_at=reinterpret_cast<std::uintptr_t>(p);
    require(current_context==p,"native start executes under exact cinematic process TLS");
    require(track==1&&sound==42&&paused,"only authored native track1 starts paused");
    if(++starts==fail_start_at)return false;
    if(start_entered){start_entered->set_value();finish_start->wait();}
    const auto id=next_id++;
    events.push_back({'s',id,0});
    const auto handles=value<std::uintptr_t>(process_at+0x210),times=value<std::uintptr_t>(process_at+0x230);
    memory->word(handles+4,id);memory->put(times+4,seconds);
    if(seconds>0)memory->word(handles+4,queue(id,10));
    return true; // Exact native behavior: queue failure is not reflected here.
}
void native_stop(void *p)
{
    require(current_context==p,"native stop executes under exact cinematic process TLS");
    const auto handles=value<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(p)+0x210);
    const auto id=value<std::uint32_t>(handles+4);
    if(id)queue(id,0);
    memory->word(handles+4,0); // Exact unchecked native clear.
}
void native_pause(void *p,bool paused)
{
    require(current_context==p,"native activation executes under exact cinematic process TLS");
    require(!paused,"activation uses native resume");
    const auto handles=value<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(p)+0x210);
    const auto id=value<std::uint32_t>(handles+4);
    if(id)queue(id,3);
}
void native_subtitles(void *p)
{
    require(current_context==p,"native subtitles execute under exact cinematic process TLS");
    const auto at=reinterpret_cast<std::uintptr_t>(p);
    const auto id=value<std::uint32_t>(value<std::uintptr_t>(at+0x210)+4);
    events.push_back({'t',id,0});memory->word(at+0x378,fail_subtitle?0:id);memory->word(at+0x37C,0x12345678);
}
void audio(Memory &m,std::uintptr_t offset)
{
    const auto p=process+offset,h=0xA00000+offset,t=h+0x100,a=h+0x200;
    m.pointer(p+0x210,h);m.pointer(p+0x218,a);m.pointer(p+0x230,t);
    m.word(h,0);m.word(h+4,static_cast<std::uint32_t>(100+offset/0x1000000));
    m.put(t,0.0f);m.put(t+4,2.5f);m.word(p+0x238,1);m.word(p+0x23C,42);
    m.word(p+0x240,0);m.word(p+0x244,0);m.handle_at(p+0x220,0,0);
    m.byte(p+0x28A,0);m.byte(p+0x28B,0);
    m.handle_at(a,0,0);m.handle_at(a+16,0,0);
}
void reset()
{
    is_frozen=true;fail_seek=fail_stop=fail_cleanup=fail_subtitle=fail_restore=false;
    starts=activations=fail_start_at=fail_activate_at=0;next_id=0x10001;events.clear();
    fail_context=false;current_context=reinterpret_cast<void *>(0x87654321);
    start_entered=nullptr;finish_start=nullptr;
    activation_entered=nullptr;finish_activation=nullptr;
}
}
namespace native_cinematic_audio
{
struct AudioTestAccess
{
    static void prepare(Runtime &r,Memory &m)
    {
        memory=&m;r.base_=base;r.size_=0x7047000;r.ready_=true;r.instance_=&r;
        r.reader_=&read_memory;r.writer_=&write_memory;r.frozen_=&::frozen;
        r.queue_=&native_queue;r.start_=&native_start;r.stop_=&native_stop;
        r.pause_=&native_pause;r.subtitles_=&native_subtitles;
        r.get_context_=&get_context;r.set_context_=&set_context;
        m.byte(base+0x6919CC0,1);
        m.word(base+0x2FFAFD4,7);m.put(0xB00090,std::array<std::uintptr_t,2>{0x55667788,0x87654321});
        r.tls_value_=&tls_value;
    }
    static std::uint32_t queue(std::uint32_t id,std::uint8_t op)
    {
        std::array<std::uint8_t,48> descriptor{};descriptor[2]=3;descriptor[3]=op;
        return Runtime::queue_hook(reinterpret_cast<void *>(base+Runtime::sound_manager_rva),id,descriptor.data());
    }
    static std::size_t retained(const Runtime &r)
    {std::size_t count=0;for(auto id:r.orphans_)count+=id!=0;return count;}
};
}
namespace
{
std::uint32_t queue(std::uint32_t id,std::uint8_t op){return native_cinematic_audio::AudioTestAccess::queue(id,op);}
Plan plan(Runtime &r,Memory &m,std::uintptr_t offset=0)
{
    const auto s=native_cinematic_scene::read_process(base,0x7047000,{node+offset,71},m);
    require(bool(s),"full native scene preflight accepted fixture");
    Plan p;require(r.capture(*s.snapshot,p),"audio Plan captures exact scene and authored ownership");return p;
}
void second_scene(Memory &m)
{
    // Add another complete independent fixture scene. Copy exact zero-actor
    // globals once; relocate only each known pointer field, never arbitrary
    // eight-byte values that could be floats, IDs or hashes.
    constexpr std::uintptr_t d=0x1000000;
    Memory source;
    for(const auto &[at,b]:source.bytes)if(at>=node&&at<base)m.bytes[at+d]=b;
    const auto pointer=[&](std::uintptr_t at,std::uintptr_t target){m.pointer(at+d,target+d);};
    pointer(node+8,process);pointer(process+0xC0,state);pointer(state,current);pointer(current+0x10,descriptor);
    pointer(process+0x1C0,actors);pointer(process+0x1D0,actor_node(0));
    for(std::size_t i=0;i<2;++i)
    {
        pointer(actors+i*16,actor_node(i));pointer(actor_node(i)+8,actor(i));
        pointer(actor(i)+0x1E70,ss(i));pointer(actor(i)+0x1A0,control(i));
        pointer(control(i)+0x20,data(i));pointer(data(i)+0x10,control(i));
        pointer(data(i)+0x1A8,actor_node(i));pointer(ss(i)+0x10,actor_node(i));
        pointer(ss(i)+0x208,node);pointer(ss(i)+0x218,chain_at(i));
    }
    audio(m,d);
}
}
int main()
{
    std::optional<native_photo_callback::Scope> callback(std::in_place,native_photo_callback::Kind::update);
    using native_cinematic_audio::AudioTestAccess;
    using native_cinematic_audio::Failure;
    {
        reset();Memory m;audio(m,0);Runtime r;AudioTestAccess::prepare(r,m);const auto p=plan(r,m);
        const auto unchanged=m.bytes;
        require(r.same_context(p)&&m.bytes==unchanged,"context validation is read-only");
        for(auto offset:{0x23C,0x240,0x244})
        {m.word(process+offset,43);require(!r.same_context(p),"changed authored/external audio rejected");m.bytes=unchanged;}
        m.word(0xA00000,111);require(!r.same_context(p),"movie/external track0 rejected");m.bytes=unchanged;
        m.handle_at(0xA00200,0x55555,12);require(!r.same_context(p),"actual legacy actor sound rejected");m.bytes=unchanged;
        m.word(process+0x238,2);require(!r.same_context(p),"unsupported selected actor track rejected");m.bytes=unchanged;
        m.word(0xA00004,200);require(r.same_context(p),"sound ID may change while authored scene stays the same");
        is_frozen=false;require(!r.restore_before_resume(std::span(&p,1),1)&&events.empty(),"thawed world rejects before native work");
        is_frozen=true;require(!r.restore_before_resume(std::span(&p,1),-1)&&events.empty(),"invalid time rejects before native work");
    }
    for(float seconds:{0.0f,1.5f})
    {
        reset();Memory m;audio(m,0);second_scene(m);Runtime r;AudioTestAccess::prepare(r,m);
        std::array plans{plan(r,m),plan(r,m,0x1000000)};
        require(r.restore_before_resume(plans,seconds),"both paused native voices prepared then resumed");
        bool activated=false;unsigned created=0,subtitles=0;
        for(const auto &event:events)
        {
            if(event.kind=='s'){require(!activated,"every create precedes first activation");++created;}
            if(event.kind=='t'){require(!activated,"every subtitle binding precedes first activation");++subtitles;}
            if(event.kind=='q'&&event.command==3){activated=true;require(created==2&&subtitles==2,"batch prepared before any activation");}
        }
        require(starts==2&&activations==2&&!AudioTestAccess::retained(r),"successful batch has no failed-cleanup IDs");
        require(current_context==reinterpret_cast<void *>(0x87654321),"success restores caller native TLS");
        require(value<std::array<std::uintptr_t,2>>(0xB00090)==std::array<std::uintptr_t,2>{0x55667788,0x87654321},"success restores exact original TLS kind and pointer");
        bool other_result=true;std::thread other([&]{other_result=r.restore_before_resume(plans,seconds);});other.join();
        require(!other_result&&r.failure()==Failure::wrong_thread,"unscoped foreign thread cannot invoke native audio");
        callback.reset();
        std::thread migrated([&]
        {
            native_photo_callback::Scope native_callback(native_photo_callback::Kind::update);
            require(bool(native_callback)&&r.restore_before_resume(plans,seconds),
                "later native Photo worker may restore the same authored audio plans");
            require(value<std::array<std::uintptr_t,2>>(0xB00090)==std::array<std::uintptr_t,2>{0x55667788,0x87654321},
                "migrated native audio call restores its complete raw process TLS pair");
        });migrated.join();
        callback.emplace(native_photo_callback::Kind::update);
    }
    for(unsigned fault=0;fault<5;++fault)
    {
        reset();Memory m;audio(m,0);second_scene(m);Runtime r;AudioTestAccess::prepare(r,m);
        std::array plans{plan(r,m),plan(r,m,0x1000000)};
        if(fault==0)fail_start_at=2;
        if(fault==1)fail_seek=true;
        if(fault==2)fail_activate_at=2;
        if(fault==3)fail_subtitle=true;
        if(fault==4)fail_stop=true;
        require(!r.restore_before_resume(plans,1.5f),"native error vetoes clock release");
        require(current_context==reinterpret_cast<void *>(0x87654321),"every failure restores caller native TLS");
        require(value<std::array<std::uintptr_t,2>>(0xB00090)==std::array<std::uintptr_t,2>{0x55667788,0x87654321},"failure restores exact original TLS kind and pointer");
        if(fault==4)
            require(value<std::uint32_t>(0xA00004)==100&&starts==0,"failed original stop retains old ID and never creates a replacement");
        else
        {
            require(value<std::uint32_t>(0xA00004)==0&&value<std::uint32_t>(0x1A00004)==0,"failed batch cleans up every created native handle");
            require(!AudioTestAccess::retained(r),"accepted cleanup has no orphan record");
        }
    }
    {
        reset();Memory m;audio(m,0);Runtime r;AudioTestAccess::prepare(r,m);const auto p=plan(r,m);
        fail_context=true;
        require(!r.restore_before_resume(std::span(&p,1),1.5f)&&events.empty(),"failed native TLS entry prevents all audio mutation");
        require(current_context==reinterpret_cast<void *>(0x87654321),"failed TLS entry preserves caller");
    }
    {
        reset();Memory m;audio(m,0);Runtime r;AudioTestAccess::prepare(r,m);const auto p=plan(r,m);
        m.word(base+0x2FFAFD4,8);
        require(!r.restore_before_resume(std::span(&p,1),1.5f)&&events.empty(),"missing native thread TLS fails before native getter dereference");
    }
    {
        reset();Memory m;audio(m,0);Runtime r;AudioTestAccess::prepare(r,m);const auto p=plan(r,m);
        fail_stop=true;fail_restore=true;
        require(!r.restore_before_resume(std::span(&p,1),1.5f)&&r.has_pending_cleanup(),"TLS restoration failure cannot lose rejected stop ID");
        fail_stop=false;fail_restore=false;is_frozen=false;
        m.word(process+0xBC,99); // Old cinematic retired; retained IDs remain safe.
        callback.reset();
        std::thread migrated_exit([&]
        {
            native_photo_callback::Scope native_callback(native_photo_callback::Kind::exit);
            require(bool(native_callback)&&r.cleanup_pending()&&!r.has_pending_cleanup(),
                "authorized different-worker post-exit cleanup does not resurrect scene or thaw clocks");
        });migrated_exit.join();
        callback.emplace(native_photo_callback::Kind::update);
    }
    {
        reset();Memory m;audio(m,0);Runtime r;AudioTestAccess::prepare(r,m);const auto p=plan(r,m);
        m.put(0xB00090,std::array<std::uintptr_t,2>{0,0});current_context=nullptr;
        require(r.restore_before_resume(std::span(&p,1),0.0f),"native caller with null raw context can be restored");
        require(value<std::array<std::uintptr_t,2>>(0xB00090)==std::array<std::uintptr_t,2>{0,0},"raw null kind/pointer remain exactly null");
    }
    {
        reset();Memory m;audio(m,0);Runtime r;AudioTestAccess::prepare(r,m);const auto p=plan(r,m);
        fail_seek=true;fail_cleanup=true;
        require(!r.restore_before_resume(std::span(&p,1),1.5f)&&AudioTestAccess::retained(r)==1,"paused failed-cleanup ID retained");
        m.pointer(base+0x691B0F8,0xC00000);m.word(0xC00000+0x6C0,0x20001);
        // A replaced generation has already left the audio system. Even if its
        // stop is no longer accepted, it must not block all later exports/seeks.
        fail_seek=false;fail_cleanup=false;fail_stop=true;
        require(r.restore_before_resume(std::span(&p,1),0.0f)&&!AudioTestAccess::retained(r),"expired queued-cleanup generation safely retires before new audio");
    }
    {
        reset();Memory m;audio(m,0);Runtime r;AudioTestAccess::prepare(r,m);const auto p=plan(r,m);
        fail_seek=true;fail_cleanup=true;
        require(!r.restore_before_resume(std::span(&p,1),1.5f),"seek queue failure plus cleanup saturation rejected");
        require(value<std::uint32_t>(0xA00004)==0x10001&&AudioTestAccess::retained(r)==1,
            "lost StartOne handle recovered in native slot and bounded retry ownership");
        fail_seek=false;fail_cleanup=false;
        require(r.restore_before_resume(std::span(&p,1),1.5f)&&AudioTestAccess::retained(r)==0,
            "later explicit retry drains failed cleanup before a new batch");
    }
    {
        reset();Memory m;audio(m,0);Runtime r;AudioTestAccess::prepare(r,m);const auto p=plan(r,m);
        std::promise<void> entered,allow_start_end,exit_started,allow_exit_end;
        auto release_start=allow_start_end.get_future(),release_exit=allow_exit_end.get_future();
        auto exit_ready=exit_started.get_future();start_entered=&entered;finish_start=&release_start;
        callback.reset();bool resumed=true;
        std::thread worker([&]
        {native_photo_callback::Scope update(native_photo_callback::Kind::update);
            resumed=r.restore_before_resume(std::span(&p,1),0.0f);});
        entered.get_future().wait();
        std::thread teardown([&]
        {native_photo_callback::ExitFence fence;exit_started.set_value();release_exit.wait();});
        while(!native_photo_callback::detail::exits.load())std::this_thread::yield();
        require(exit_ready.wait_for(std::chrono::milliseconds(30))==std::future_status::timeout,
            "forced exit cannot retire audio while original StartOne is in flight");
        allow_start_end.set_value();worker.join();
        require(exit_ready.wait_for(std::chrono::seconds(2))==std::future_status::ready,
            "native audio callback drains before teardown without a scheduler wait");
        require(!resumed&&starts==1&&activations==0&&r.has_pending_cleanup(),
            "revoked audio batch preserves its created ID and never activates or resumes clocks");
        require(value<std::uint32_t>(0xA00004)==0x10001&&AudioTestAccess::retained(r)==1,
            "returned native handle remains correctly owned through the exit race");
        allow_exit_end.set_value();teardown.join();start_entered=nullptr;finish_start=nullptr;
        m.word(process+0xBC,99);is_frozen=false;
        callback.emplace(native_photo_callback::Kind::exit);
        require(r.cleanup_pending()&&!r.has_pending_cleanup(),"later exit callback safely drains the retained native ID");
        callback.reset();callback.emplace(native_photo_callback::Kind::update);
    }
    {
        reset();Memory m;audio(m,0);second_scene(m);Runtime r;AudioTestAccess::prepare(r,m);
        std::array plans{plan(r,m),plan(r,m,0x1000000)};
        std::promise<void> activated,allow_activation_end,exit_started,allow_exit_end;
        auto release_activation=allow_activation_end.get_future(),release_exit=allow_exit_end.get_future();
        auto exit_ready=exit_started.get_future();activation_entered=&activated;finish_activation=&release_activation;
        callback.reset();bool resumed=true;
        std::thread worker([&]
        {native_photo_callback::Scope update(native_photo_callback::Kind::update);
            resumed=r.restore_before_resume(plans,0.0f);});
        activated.get_future().wait();
        std::thread teardown([&]
        {native_photo_callback::ExitFence fence;exit_started.set_value();release_exit.wait();});
        while(!native_photo_callback::detail::exits.load())std::this_thread::yield();
        require(exit_ready.wait_for(std::chrono::milliseconds(30))==std::future_status::timeout,
            "forced teardown waits while first native activation is in flight");
        allow_activation_end.set_value();worker.join();
        require(exit_ready.wait_for(std::chrono::seconds(2))==std::future_status::ready,
            "failed mid-activation batch releases its Action before native teardown");
        require(!resumed&&starts==2&&activations==1&&AudioTestAccess::retained(r)==2,
            "revocation after first activation retains both created IDs and refuses second activation");
        // The first accepted resume may already be audible. Revoked Actions
        // cannot safely call Stop, so ownership must survive for later cleanup;
        // this fixture deliberately does not claim every failure stays paused.
        unsigned premature_stops=0;
        for(const auto &event:events)
            premature_stops+=event.kind=='q'&&event.command==0&&event.id>=0x10000;
        require(premature_stops==0&&current_context==reinterpret_cast<void *>(0x87654321),
            "revoked rollback invokes no unauthorized native Stop and still restores caller TLS");
        allow_exit_end.set_value();teardown.join();activation_entered=nullptr;finish_activation=nullptr;
        m.word(process+0xBC,99);m.word(process+0x1000000+0xBC,99);is_frozen=false;
        callback.emplace(native_photo_callback::Kind::exit);
        const auto cleanup_start=events.size();
        require(r.cleanup_pending()&&!r.has_pending_cleanup(),"fresh exit callback drains partial-activation IDs after both scenes retire");
        std::array<bool,2> stopped{};
        for(std::size_t i=cleanup_start;i<events.size();++i)
            if(events[i].kind=='q'&&events[i].command==0&&events[i].id>=0x10001&&events[i].id<=0x10002)
                stopped[events[i].id-0x10001]=true;
        require(stopped[0]&&stopped[1],"later native cleanup stops both the activated and still-paused voice");
        callback.reset();callback.emplace(native_photo_callback::Kind::update);
    }
    std::printf("PASS: %u native cinematic audio ownership, rollback and batch-order checks.\n",checks);
}
