#include "native_cinematic_scene_fixture.hpp"
#include "../src/native_cinematic_plan.hpp"
#include "../src/native_cinematic_receiver.hpp"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>

using namespace native_cinematic_scene;
namespace
{
using namespace cinematic_scene_fixture;
Memory *receiver_memory=nullptr;
void *receiver_context=nullptr;
constexpr std::uintptr_t receiver_tls=0x990000;
unsigned receiver_calls=0;
bool receiver_frozen=true,receiver_ignore=false,receiver_tls_write=true,receiver_tls_switch=false;
bool fixture_read(std::uintptr_t at,void*out,std::size_t count){return receiver_memory&&(*receiver_memory)(at,out,count);}
bool fixture_write(std::uintptr_t at,const void*value,std::size_t count)
{
    if(!receiver_tls_write||at!=receiver_tls+0x90||count!=16)return false;
    const auto *bytes=static_cast<const std::uint8_t*>(value);
    for(std::size_t i=0;i<count;++i)receiver_memory->byte(at+i,bytes[i]);
    return true;
}
LPVOID WINAPI fixture_tls(DWORD index)
{return index==7?reinterpret_cast<void*>(receiver_tls+(receiver_tls_switch?0x1000:0)):nullptr;}
bool fixture_frozen(std::uintptr_t){return receiver_frozen;}
void *fixture_get_context()
{
    std::array<std::uintptr_t,2> pair{};
    require(fixture_read(receiver_tls+0x90,pair.data(),sizeof(pair)),"fixture TLS pair readable");
    return pair[0]&&pair[1]?reinterpret_cast<void*>(pair[1]):receiver_context;
}
void fixture_set_context(void *context)
{receiver_memory->put(receiver_tls+0x90,std::array<std::uintptr_t,2>{0x2FBA5BDA,reinterpret_cast<std::uintptr_t>(context)});}
void fixture_set_seconds(void *owner,float seconds)
{
    ++receiver_calls;
    std::size_t index=2;
    for(std::size_t i=0;i<2;++i)if(reinterpret_cast<std::uintptr_t>(owner)==ss(i))index=i;
    require(index<2&&fixture_get_context()==reinterpret_cast<void*>(actor(index)),"receiver executes with exact actor TLS");
    if(receiver_ignore)return;
    receiver_memory->put(chain_at(index)+0x238,seconds);
    receiver_memory->put(chain_at(index)+0x230,seconds/5);
    std::array<std::byte,12> time{};std::memcpy(time.data(),&seconds,4);
    receiver_memory->put(chain_at(index)+0x238,time);receiver_memory->put(chain_at(index)+0x244,time);
}
}
namespace native_cinematic_rewind
{
struct ReceiverTestAccess
{
    static void prepare(Receiver &r,Memory &m)
    {
        receiver_memory=&m;r.reader_=&fixture_read;r.frozen_=&fixture_frozen;
        r.writer_=&fixture_write;r.tls_value_=&fixture_tls;
        m.word(base+native_process_context::tls_index_rva,7);
        m.put(receiver_tls+0x90,std::array<std::uintptr_t,2>{0xABCDEF,0});
        for(const auto &s:r.signatures)m.put(base+s.rva,s.bytes);
    }
    static void methods(Receiver&r)
    {r.set_seconds_=&fixture_set_seconds;r.get_context_=&fixture_get_context;r.set_context_=&fixture_set_context;}
};
}
int main()
{
    Memory valid;const auto original=valid.bytes;
    const auto result=read_current(base,image_size,valid);
    require(bool(result),"complete current-process scene accepted");
    require(result.snapshot->actor_count==2&&result.snapshot->master_chain==chain_at(0),"master found by generation handle");
    require(result.snapshot->seconds==2.5f&&std::abs(result.snapshot->duration-10)<0.001f,"native bound time and duration");
    require(valid.bytes==original,"read-only preflight preserves every fixture byte");
    const auto rejects=[](auto change,Failure expected)
    {
        Memory m;change(m);const auto before=m.bytes;const auto r=read_current(base,image_size,m);
        require(!r&&r.failure==expected,"invalid scene fails with specific reason");
        require(m.bytes==before,"rejection never writes memory");
    };
    rejects([](Memory&m){m.byte(base+0x1E48873,0);},Failure::unsupported);
    rejects([](Memory&m){m.word(base+0x371A348,4);},Failure::movie);
    rejects([](Memory&m){m.word(process+0xBC,72);},Failure::inactive);
    rejects([](Memory&m){m.pointer(state+8,0x170000);},Failure::transition);
    rejects([](Memory&m){m.byte(process+0x338,1);},Failure::transition);
    rejects([](Memory&m){m.word(process+0x2BC,0x1234);},Failure::transition);
    rejects([](Memory&m){m.word(process+0x1F8,1);m.handle_at(process+0x200,actor_node(1),101);},Failure::transition);
    rejects([](Memory&m){m.put(process+0x264,2.0f);},Failure::pending_seek);
    rejects([](Memory&m){m.word(process+0x17C,65);},Failure::malformed);
    rejects([](Memory&m){m.word(process+0x17C,0);},Failure::malformed);
    rejects([](Memory&m){m.word(actor(1)+0xBC,999);},Failure::missing_actor);
    rejects([](Memory&m){m.pointer(data(1)+0x10,control(0));},Failure::missing_actor);
    rejects([](Memory&m){m.handle_at(actors+16,actor_node(0),100);},Failure::malformed);
    rejects([](Memory&m){m.byte(base+0x10FD110,0xE9);},Failure::unsupported_ss_getter);
    rejects([](Memory&m){m.pointer(base+0x2A4BFE8+0x358,0x100);},Failure::unsupported_ss_getter);
    rejects([](Memory&m){m.word(ss(1)+0x210,72);},Failure::wrong_cinematic);
    rejects([](Memory&m){m.word(chain_at(1)+0x184,42);},Failure::wrong_cinematic);
    rejects([](Memory&m){m.word(chain_at(1)+0x180,17);},Failure::wrong_cinematic);
    rejects([](Memory&m){m.word(chain_at(1)+0x228,2);},Failure::wrong_cinematic);
    rejects([](Memory&m){m.put(chain_at(1)+0x238,std::numeric_limits<float>::quiet_NaN());},Failure::wrong_cinematic);
    rejects([](Memory&m){m.put(chain_at(1)+0x230,-0.1f);},Failure::wrong_cinematic);
    rejects([](Memory&m){m.put(chain_at(1)+0x1A8,std::int64_t{0});},Failure::wrong_cinematic);
    rejects([](Memory&m){m.handle_at(process+0x1D0,actor_node(2),102);},Failure::missing_actor);
    for(const auto watched:{node+8,actor(1)+0xBC,chain_at(0)+0x238})
    {
        Memory m;unsigned seen=0;
        m.before_read=[&](Memory &memory,std::uintptr_t at)
        {if(at==watched&&++seen==2)memory.byte(at,memory.bytes[at]^1);};
        const auto r=read_current(base,image_size,m);
        require(!r&&r.failure==Failure::unstable,"torn process, actor or bound time rejected");
    }
    for(const auto missing:{actor(1)+0xBC,data(1)+0x10,ss(0)+0x218,chain_at(1)+0x1B0})
    {
        Memory m;m.bytes.erase(missing);require(!read_current(base,image_size,m),"unmapped final actor data fails entire cohort");
    }
    require(!read_current(base,0x1000,valid),"short image rejected");
    require(!read_current(std::numeric_limits<std::uintptr_t>::max()-0x1000,image_size,valid),"overflowing image rejected");
    const auto registry=cinematic_scene_fixture::add_registry;
    Memory tree;registry(tree);
    const auto batch=read_batch(base,image_size,tree);
    require(batch&&batch->actors==2&&batch->links.count==1,"complete same-pass scene batch");
    const auto retained=std::make_unique<Batch>(),confirmation=std::make_unique<Batch>();
    const auto retained_registry=std::make_unique<RegistryWorkspace>();
    retained->scenes[7].process=0x123456;retained_registry->first.count=255;
    require(read_batch_into(base,image_size,tree,*retained,*confirmation,*retained_registry)&&*retained==*batch,
            "retained native workspace clears old unused scenes and registry records");
    require(!read_batch_into(base,image_size,tree,*retained,*retained,*retained_registry),
            "matching-observation guard rejects aliased workspace buffers");
    for(float target:{0.0f,1.0f,2.5f,4.9f})
        require(target_in_loaded_sequences(*batch,target,tree),"loaded sequence target accepted for every actor");
    for(float target:{-1.0f,5.0f,9.0f,std::numeric_limits<float>::quiet_NaN()})
        require(!target_in_loaded_sequences(*batch,target,tree),"cross-sequence or nonfinite target rejected before mutation");
    auto moved=*batch;moved.scenes[0].seconds=1.0f;moved.scenes[0].actors[0].seconds=1.0f;
    moved.scenes[0].actors[0].normalized=0.2f;
    require(same_lifetime(*batch,moved),"time changes alone retain session lifetime");
    moved.scenes[0].actors[0].chain+=8;
    require(!same_lifetime(*batch,moved),"chain replacement invalidates pending work");
    moved=*batch;++moved.scenes[0].actors[1].sequence;
    require(!same_lifetime(*batch,moved),"sequence change invalidates loaded-sequence scope");
    unsigned boundary_reads=0;
    tree.before_read=[&](Memory&m,std::uintptr_t at)
    {if(at==chain_at(1)+0x1A0&&++boundary_reads==2)m.put(at,std::int64_t{1});};
    require(!target_in_loaded_sequences(*batch,1.0f,tree),"torn final actor sequence bounds rejected");
    tree.before_read={};tree.put(chain_at(1)+0x1A0,std::int64_t{0});
    auto links=read_linked_processes(base,image_size,Handle{node,71},tree);
    require(links&&links->count==1&&links->handles[0]==Handle{node,71},"registry returns current process without fabricated slaves");
    const auto slave=[](Memory &m,std::uintptr_t object,std::uintptr_t indirect,std::uint32_t generation)
    {
        m.pointer(object,base+0x2B957A8);m.pointer(object+0xA8,indirect);m.pointer(indirect+8,object);
        m.word(object+0xBC,generation);m.pointer(object+0x88,0);m.pointer(object+0x90,0);
        m.pointer(object+0x30,0x190100);m.byte(object+0x3C,1);m.byte(object+0x40,0);
        m.handle_at(object+0x1E0,node,71);
    };
    slave(tree,0x300000,0x310000,72);tree.pointer(process+0x90,0x310000);
    require(!read_batch(base,image_size,tree),"unreadable linked actor set cannot be silently omitted");
    links=read_linked_processes(base,image_size,Handle{node,71},tree);
    require(links&&links->count==2&&links->handles[1]==Handle{0x310000,72},"generation-linked slave included");
    tree.word(0x300000+0x1E8,70);
    links=read_linked_processes(base,image_size,Handle{node,71},tree);
    require(links&&links->count==1,"stale parent generation is not a matching slave");
    tree.word(0x300000+0x1E8,71);tree.pointer(0x300000,base+0x2B957B0);
    require(!read_linked_processes(base,image_size,Handle{node,71},tree),"unsupported derived cinematic cannot be omitted");
    tree.pointer(0x300000,base+0x2B957A8);tree.pointer(0x300000+0x90,node);
    require(!read_linked_processes(base,image_size,Handle{node,71},tree),"registry cycle rejected");
    tree.pointer(0x300000+0x90,0);
    unsigned reads=0;tree.before_read=[&](Memory &m,std::uintptr_t at)
    {if(at==0x300000+0x1E8&&++reads==2)m.word(at,70);};
    require(!read_linked_processes(base,image_size,Handle{node,71},tree),"torn linked generation rejected");
    tree.before_read={};tree.word(0x300000+0x1E8,71);
    tree.word(base+0x6AA1074,4096);
    require(!read_linked_processes(base,image_size,Handle{node,71},tree),"invalid native class index rejected");
    tree.word(base+0x6AA1074,5);
    std::uintptr_t previous=0x300000;
    for(std::size_t i=1;i<8;++i)
    {
        const auto object=0x300000+i*0x1000,indirect=0x500000+i*0x1000;
        slave(tree,object,indirect,static_cast<std::uint32_t>(72+i));
        tree.pointer(previous+0x90,indirect);previous=object;
    }
    require(!read_linked_processes(base,image_size,Handle{node,71},tree),"excess linked processes reject instead of truncating");
    {
        using namespace native_cinematic_rewind;
        Memory m;registry(m);Receiver receiver;ReceiverTestAccess::prepare(receiver,m);
        require(!receiver.initialize(base,image_size,false),"receiver refuses unverified host");
        m.byte(base+0x16A2ED0,0x90);
        require(!receiver.initialize(base,image_size,true),"receiver rejects patched native TLS method");
        ReceiverTestAccess::prepare(receiver,m);
        require(receiver.initialize(base,image_size,true),"receiver accepts complete exact native prefixes");
        ReceiverTestAccess::methods(receiver);receiver_context=reinterpret_cast<void*>(0x654321);
        auto expected=read_batch(base,image_size,m);require(bool(expected),"receiver fixture scene ready");
        receiver_calls=0;receiver_frozen=false;
        require(!receiver.apply(*expected,1.0f)&&receiver_calls==0,"unexpected thaw never enters first native receiver");
        receiver_frozen=true;
        require(!receiver.apply(*expected,5.0f)&&receiver_calls==0,"cross-sequence seek has no partial mutation");
        const auto applied=receiver.apply(*expected,1.0f);
        require(bool(applied)&&applied.applied==2&&applied.attempted==2&&applied.tls_restored,"all actors acknowledge exact native time");
        require(receiver_context==reinterpret_cast<void*>(0x654321),"previous native context restored after whole cohort");
        require(!receiver.apply(*expected,2.0f)&&receiver_calls==2,"stale copied request is rejected before receiver calls");
        expected=read_batch(base,image_size,m);receiver_ignore=true;
        const auto missing=receiver.apply(*expected,2.0f);receiver_ignore=false;
        require(!missing&&missing.failure==Receiver::Failure::incomplete_receiver&&missing.attempted==1&&missing.applied==0,
                "receiver no-op cannot be reported as deformation or full commit");
        require(receiver_context==reinterpret_cast<void*>(0x654321),"failed receiver restores native TLS too");
        for(const auto pair:{std::array<std::uintptr_t,2>{0,0},{0x2FBA5BDA,0},{0x1234,0x987654},{0,0x987654}})
        {
            m.put(receiver_tls+0x90,pair);expected=read_batch(base,image_size,m);
            const auto result=receiver.apply(*expected,1.25f);
            std::array<std::uintptr_t,2> restored{};fixture_read(receiver_tls+0x90,restored.data(),sizeof(restored));
            require(bool(result)&&restored==pair,"all native fallback and foreign TLS kinds restore byte-exact");
        }
        expected=read_batch(base,image_size,m);m.word(base+native_process_context::tls_index_rva,TLS_OUT_OF_INDEXES);
        const auto before_calls=receiver_calls;
        require(!receiver.apply(*expected,1.5f)&&receiver_calls==before_calls,"missing TLS refuses every receiver before mutation");
        m.word(base+native_process_context::tls_index_rva,7);receiver_tls_write=false;
        const auto damaged=receiver.apply(*expected,1.5f);receiver_tls_write=true;
        require(!damaged&&!damaged.tls_restored&&!damaged.rolled_back&&damaged.attempted==1,
                "failed exact TLS restoration stops cohort and forbids unsafe rollback");
        m.put(receiver_tls+0x90,std::array<std::uintptr_t,2>{0xABCDEF,0});
        const native_process_context::Methods methods{&fixture_read,&fixture_write,&fixture_tls,&fixture_get_context,&fixture_set_context};
        const auto replaced=native_process_context::invoke(base,methods,reinterpret_cast<void*>(actor(0)),[]
        {receiver_tls_switch=true;});
        receiver_tls_switch=false;
        require(replaced.executed&&!replaced.restored,"replacement of native TLS block forbids write to previous block");
    }
    std::printf("Native cinematic scene: %u checks passed. No game process opened.\n",checks);
}
