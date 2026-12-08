#include "../src/native_character_refresh.hpp"
#include "native_character_refresh_prefixes.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <thread>
#include <future>
#include <chrono>

static void require(bool value,const char *text)
{if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
template<class T>static void put(std::uintptr_t at,T value){std::memcpy(reinterpret_cast<void *>(at),&value,sizeof(value));}
template<class T>static T get(std::uintptr_t at){T value{};std::memcpy(&value,reinterpret_cast<void *>(at),sizeof(value));return value;}
static std::uintptr_t image=0;
static std::vector<int> order;
static std::atomic<bool> block_first{false},entered_first{false},allow_first{false};
static bool accept=true;
static bool prepare_accept=true;
static native_character_refresh::Runtime *cancel_runtime=nullptr;
static void *cancel_client=nullptr;
static int cancel_at=0;
static unsigned calls[4]{};
static void (*nested_first_call)()=nullptr;
static void (*first_tail_call)(void *)=nullptr;
static bool inline_second=false,inline_third=false,recursive_first=false;
static std::vector<native_character_refresh::CohortObservation> observations;
static void record_observation(void *job,std::uint32_t phase)
{
    const auto observation=native_character_refresh::Runtime::current_cohort();
    if(!observation)return;
    require(observation->phase==phase && observation->owner.data==get<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(job)+8),
        "cohort observer receives only the currently executing selected owner and phase");
    observations.push_back(*observation);
}
static void creator_body(void *data,void *context)
{
    ++calls[0];const auto c=reinterpret_cast<std::uintptr_t>(context),j=get<std::uintptr_t>(c+0x68);
    const auto d=reinterpret_cast<std::uintptr_t>(data);
    put(j,get<std::uintptr_t>(d+0x10));put(j+8,d);put(c+0x68,j+0x38);
    if(cancel_at==1)cancel_runtime->cancel(cancel_client);
}
static void first_body(void *job)
{
    ++calls[1];entered_first=true;
    if(nested_first_call){const auto nested=nested_first_call;nested_first_call=nullptr;nested();}
    while(block_first&&!allow_first)std::this_thread::yield();
    if(get<std::uint8_t>(reinterpret_cast<std::uintptr_t>(job)+0x14)==0)
        reinterpret_cast<void (*)(void *)>(image+0x1A91230)(job);
    record_observation(job,1);
    order.push_back(30);
    if(first_tail_call)first_tail_call(job);
    if(recursive_first){recursive_first=false;reinterpret_cast<void (*)(void *)>(image+0x1A911A0)(job);}
    if(inline_second)reinterpret_cast<void (*)(void *)>(image+0x1A928F0)(job);
}
static void second_body(void *job)
{
    ++calls[2];record_observation(job,2);order.push_back(32);
    if(inline_third)reinterpret_cast<void (*)(void *)>(image+0x1A92A00)(job);
}
static void third_body(void *job){++calls[3];record_observation(job,3);order.push_back(33);}
static void begin_body(void *,float dt){require(dt==0,"original BeginStep receives exact zero delta");order.push_back(20);}
static void scheduler_body(void *,std::uint32_t,bool,void *);
static bool publisher_body(void *,bool);
static bool validate(void *,const native_character_refresh::Ticket &){return accept;}
static bool prepare(void *,const native_character_refresh::Ticket &)
{order.push_back(5);if(cancel_at==5)cancel_runtime->cancel(cancel_client);return prepare_accept;}
static void begin(void *,const native_character_refresh::Ticket &){order.push_back(10);}
static void after(void *,const native_character_refresh::Ticket &,native_character_refresh::Completion c)
{order.push_back(40+static_cast<int>(c.phase));if(cancel_at==40+static_cast<int>(c.phase))cancel_runtime->cancel(cancel_client);}

static void bytes(std::uintptr_t at,std::initializer_list<unsigned char> code)
{std::memcpy(reinterpret_cast<void *>(at),code.begin(),code.size());}
static std::uintptr_t call(std::uintptr_t at,void *function)
{
    bytes(at,{0x48,0xB8});put(at+2,reinterpret_cast<std::uintptr_t>(function));bytes(at+10,{0xFF,0xD0});return at+12;
}
template<std::size_t N>static std::uintptr_t prefix(std::uintptr_t rva,const std::array<std::uint8_t,N> &p)
{std::memcpy(reinterpret_cast<void *>(image+rva),p.data(),p.size());return image+rva+p.size();}
static void executable(std::uintptr_t at)
{
    DWORD old=0;require(VirtualProtect(reinterpret_cast<void *>(at&~std::uintptr_t{0xFFF}),0x1000,PAGE_EXECUTE_READ,&old)!=0,
        "make native prefix fixture executable");
}
static void prepare_image()
{
    image=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x4100000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(image!=0,"allocate private executable fixture");
    auto at=prefix(0x1781390,native_creator_prefix);
    bytes(at,{0x48,0x83,0xEC,0x20});at=call(at+4,reinterpret_cast<void *>(&creator_body));
    bytes(at,{0x48,0x83,0xC4,0x20,0x41,0x5F,0x41,0x5E,0x41,0x5D,0x41,0x5C,0x5D,0xC3});
    at=prefix(0x1A911A0,native_first_prefix);at=call(at,reinterpret_cast<void *>(&first_body));
    bytes(at,{0x4C,0x8B,0x64,0x24,0x58,0x48,0x83,0xC4,0x68,0xC3});
    at=call(image+0x1A91403,reinterpret_cast<void *>(&first_body));
    bytes(at,{0x4C,0x8B,0x64,0x24,0x58,0x48,0x83,0xC4,0x68,0xC3});
    // Exact native return address after the guarded BeginStep call. This is an
    // actual x64 call instruction, not a test-only bypass of the return guard.
    at=image+0x1A91230;
    bytes(at,{0x48,0x83,0xEC,0x28,0x48,0x8B,0x09,0x0F,0x57,0xC9,0x90,0x90,0x90,0xE8});
    put<std::int32_t>(at+14,static_cast<std::int32_t>(0x1A78A60-0x1A91242));
    bytes(at+18,{0x48,0x83,0xC4,0x28,0xC3});
    at=prefix(0x1A928F0,native_second_prefix);
    bytes(at,{0x48,0x8B,0x5C,0x24,0x30,0x48,0x8B,0x74,0x24,0x38,0x48,0x83,0xC4,0x28,0xC3});
    bytes(image+0x1A92260,{0x48,0xB8});put(image+0x1A92262,reinterpret_cast<std::uintptr_t>(&second_body));
    bytes(image+0x1A9226A,{0xFF,0xE0});
    at=prefix(0x1A92A00,native_third_prefix);at=call(at,reinterpret_cast<void *>(&third_body));
    bytes(at,{0x48,0x81,0xC4,0xD0,0x05,0x00,0x00,0x41,0x5F,0x41,0x5E,0x41,0x5D,0x41,0x5C,0x5F,0xC3});
    at=prefix(0x1A78A60,native_begin_prefix);at=call(at,reinterpret_cast<void *>(&begin_body));
    bytes(at,{0xC5,0xF8,0x28,0x7C,0x24,0x30,0x48,0x83,0xC4,0x50,0x41,0x5E,0x41,0x5C,0x5F,0xC3});
    at=prefix(0x17816B0,native_scheduler_prefix);at=call(at,reinterpret_cast<void *>(&scheduler_body));
    bytes(at,{0x48,0x81,0xC4,0x60,0x07,0x00,0x00,0x41,0x5F,0x41,0x5E,0x41,0x5C,0x5F,0x5E,0x5D,0x41,0x5D,0xC3});
    at=prefix(0x15B4560,native_publisher_prefix);at=call(at,reinterpret_cast<void *>(&publisher_body));
    bytes(at,{0x48,0x83,0xC4,0x30,0x41,0x5F,0x41,0x5E,0x41,0x5D,0x41,0x5C,0x5F,0xC3});
    // The guarded native MOV DL,1 / MOV RCX,RSI / CALL publisher executes at
    // its actual RVA. The hook must distinguish this from direct publishers.
    bytes(image+0x17822C0,{0x56,0x48,0x83,0xEC,0x20,0x48,0x8B,0xF1});
    std::memset(reinterpret_cast<void *>(image+0x17822C8),0x90,9);
    std::memcpy(reinterpret_cast<void *>(image+0x17822D1),native_character_refresh::layout::publication_call.data(),10);
    bytes(image+0x17822DB,{0x48,0x83,0xC4,0x20,0x5E,0xC3});executable(image+0x17822C0);
    for(const auto &s:native_character_refresh::layout::signatures)executable(image+s.rva);
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(image),0x4100000);
}
struct Fixture
{
    alignas(16) std::array<std::byte,0x200> actor{};
    alignas(16) std::array<std::byte,0x100> animation{};
    alignas(16) std::array<std::byte,0x300> data{};
    alignas(16) std::array<std::byte,0x20> node{};
    alignas(16) std::array<std::byte,0x200> clocks{};
    alignas(16) std::array<std::byte,0x80> jobs{},context{};
    native_character_refresh::Identity identity{};
    std::uintptr_t job=0;
    Fixture()
    {
        const auto a=reinterpret_cast<std::uintptr_t>(actor.data()),c=reinterpret_cast<std::uintptr_t>(animation.data());
        const auto d=reinterpret_cast<std::uintptr_t>(data.data()),n=reinterpret_cast<std::uintptr_t>(node.data());
        const auto clock=reinterpret_cast<std::uintptr_t>(clocks.data());job=reinterpret_cast<std::uintptr_t>(jobs.data());
        put(n+8,a);put(a+0xBC,std::uint32_t{49});put(a+0x1A0,c);put(c+0x20,d);put(d+0x10,c);
        put(d+0x1A8,n);put(d+0x1B0,std::uint32_t{49});put(d+0xC,1.0f);
        put(clock,image+0x28FB968);put(image+0x37E0250,clock);put(image+0x3FE1088,clock);
        put(image+0x3EC258C,std::uint8_t{1});
        for(unsigned i=0;i<3;++i)put(clock+i*0x70+0xA0,std::int16_t{1});
        identity={n,a,c,d,49};reset_job();
    }
    void reset_job()
    {
        jobs={};put(job+0x14,std::uint8_t{1});put(reinterpret_cast<std::uintptr_t>(context.data())+0x68,job);
        order.clear();for(auto &c:calls)c=0;accept=true;prepare_accept=true;cancel_at=0;block_first=false;entered_first=false;allow_first=false;
    }
};
#include "native_character_refresh_cohort_cases.hpp"
int main(int argc,char **argv)
{
    prepare_image();Fixture f;
    const auto create=reinterpret_cast<void (*)(void *,void *)>(image+0x1781390);
    const auto first=reinterpret_cast<void (*)(void *)>(image+0x1A911A0);
    const auto second=reinterpret_cast<void (*)(void *)>(image+0x1A928F0);
    const auto third=reinterpret_cast<void (*)(void *)>(image+0x1A92A00);
    if(argc>1&&std::strcmp(argv[1],"guard")==0)
    {
        DWORD old=0;VirtualProtect(reinterpret_cast<void *>(image+0x1781000),0x1000,PAGE_READWRITE,&old);
        native_character_refresh::Runtime r;require(!r.install(image,0x4100000),"non-executable guard fails without hook");return 0;
    }
    if(argc>1&&std::strcmp(argv[1],"publication")==0)
    {
        DWORD old=0;VirtualProtect(reinterpret_cast<void *>(image+0x1782000),0x1000,PAGE_READWRITE,&old);
        put(image+0x17822D1,std::uint8_t{0x90});executable(image+0x17822D1);
        native_character_refresh::Runtime r;require(!r.install(image,0x4100000),"foreign publication call rejects before hook preparation");return 0;
    }
    if(argc>1&&std::strcmp(argv[1],"conflict")==0)
    {
        require(MH_Initialize()==MH_OK,"initialize conflict fixture");void *saved=nullptr;
        require(MH_CreateHook(reinterpret_cast<void *>(first),reinterpret_cast<void *>(&first_body),&saved)==MH_OK,"prepare foreign existing hook");
        native_character_refresh::Runtime r;require(!r.install(image,0x4100000),"partial preparation fails");
        require(MH_RemoveHook(reinterpret_cast<void *>(create))==MH_ERROR_NOT_CREATED,"own prepared prefix rolled back");
        require(MH_RemoveHook(reinterpret_cast<void *>(first))==MH_OK,"foreign prepared hook preserved");return 0;
    }
    native_character_refresh::Runtime r;require(r.install(image,0x4100000),r.error()?r.error():"install native prefixes");
    cancel_runtime=&r;cancel_client=&f;
    native_character_refresh::Ticket t{f.identity,7,1,&f,&validate,&prepare,&begin,&after};
    require(r.queue(t),"queue valid frozen target");create(f.data.data(),f.context.data());
    require(get<std::uint8_t>(f.job+0x14)==0,"one shared native pause byte released");
    require(!r.queue(t),"concurrent refresh rejected");first(f.jobs.data());second(f.jobs.data());third(f.jobs.data());
    require((order==std::vector<int>{5,10,20,30,41,32,42,33,43}),"prepare/callback/native BeginStep/three phase order");
    require(calls[0]==1&&calls[1]==1&&calls[2]==1&&calls[3]==1&&!r.pending(&f),"originals once and job pointer released");
    // Cancellation after selection restores the original shared byte before any
    // BeginStep callback, and still lets native job dependency cleanup execute.
    f.reset_job();++t.serial;require(r.queue(t),"queue second request");create(f.data.data(),f.context.data());
    require(r.cancel(&f),"selected request drains");first(f.jobs.data());second(f.jobs.data());third(f.jobs.data());
    require(get<std::uint8_t>(f.job+0x14)==1&&order[1]==30,"cancel before first prevents event and restores pause");
    f.reset_job();++t.serial;require(r.queue(t),"queue generation test");create(f.data.data(),f.context.data());
    put(t.owner.actor+0xBC,std::uint32_t{50});first(f.jobs.data());second(f.jobs.data());third(f.jobs.data());
    require(get<std::uint8_t>(f.job+0x14)==1&&order[1]==30,"recycled actor rejects selected request");put(t.owner.actor+0xBC,std::uint32_t{49});
    f.reset_job();++t.serial;prepare_accept=false;require(r.queue(t),"queue failed-preflight test");
    create(f.data.data(),f.context.data());
    require(get<std::uint8_t>(f.job+0x14)==1&&!r.pending(&f)&&order==std::vector<int>{5,40},
        "failed preparation preserves pause and releases ticket without native refresh");
    for(const int stage:{1,5})
    {
        f.reset_job();++t.serial;cancel_at=stage;require(r.queue(t),"queue synchronous creator cancellation");
        create(f.data.data(),f.context.data());
        require(get<std::uint8_t>(f.job+0x14)==1&&!r.pending(&f)&&order.back()==40,
            "native creator/preflight cancellation cannot self-deadlock or release pause");
    }
    f.reset_job();++t.serial;cancel_at=41;require(r.queue(t),"queue synchronous phase observer cancellation");
    create(f.data.data(),f.context.data());first(f.jobs.data());second(f.jobs.data());third(f.jobs.data());
    require(!r.pending(&f)&&calls[1]==1&&calls[2]==1&&calls[3]==1,
        "synchronous after callback cancellation drains original phases without self-deadlock");
    f.reset_job();++t.serial;put(t.owner.data+0x2D4,0.01f);require(r.queue(t),"queue accumulated-dt test");
    create(f.data.data(),f.context.data());require(get<std::uint8_t>(f.job+0x14)==1,"nonzero accumulated dt cannot thaw job");
    require(!r.cancel(&f),"unselected request cancels immediately");put(t.owner.data+0x2D4,0.0f);
    f.reset_job();++t.serial;require(r.queue(t),"queue release barrier test");create(f.data.data(),f.context.data());
    block_first=true;std::thread worker([&]{first(f.jobs.data());});while(!entered_first)std::this_thread::yield();
    auto released=std::async(std::launch::async,[&]{return r.cancel(&f);});
    require(released.wait_for(std::chrono::milliseconds(40))==std::future_status::timeout,"release waits for active native phase");
    allow_first=true;worker.join();require(released.get(),"remaining phases still drain after release");
    second(f.jobs.data());third(f.jobs.data());require(!r.pending(&f),"final native phase releases ticket");
    // Calls made outside the exact native first-job call site are pass-through.
    order.clear();reinterpret_cast<void (*)(void *,float)>(image+0x1A78A60)(f.animation.data(),0);
    require(order==std::vector<int>{20},"unscoped native BeginStep never dispatches client work");
    run_cohort(r);
    std::puts("PASS: native seven-prologue relocation, zero-time phase order, ownership, cohort publication/cancellation and release barrier.");
}
