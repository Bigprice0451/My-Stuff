#include "../src/native_cutscene_photo_key.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>

static unsigned checks=0,native_calls=0,scene_reads=0;
static bool original_result=false;
static unsigned availability_calls=0;
static bool available(std::uintptr_t,void *,std::uint8_t *reason,std::uintptr_t)
{++availability_calls;if(reason)*reason=7;return true;}
static std::optional<bool> scene=true;
static std::uint64_t test_milliseconds=1000;
static std::uint64_t clock_milliseconds(){return test_milliseconds;}
static void *seen_context=nullptr;
static std::uint32_t seen_action=0;
static std::uint8_t seen_mode=0;
static void require(bool ok,const char *why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
static void bytes(std::uintptr_t p,std::initializer_list<unsigned char> values){std::memcpy(reinterpret_cast<void *>(p),values.begin(),values.size());}
template<class T>static void put(std::uintptr_t p,T value){std::memcpy(reinterpret_cast<void *>(p),&value,sizeof(value));}
static bool original(void *context,std::uint32_t action,std::uint8_t mode)
{++native_calls;seen_context=context;seen_action=action;seen_mode=mode;return original_result;}
static std::optional<bool> cinematic(std::uintptr_t){++scene_reads;return scene;}
static void caller(std::uintptr_t p,std::uintptr_t target)
{bytes(p-4,{0x48,0x83,0xEC,0x28,0xE8});put(p+1,std::int32_t(target-p-5));bytes(p+5,{0x48,0x83,0xC4,0x28,0xC3});}
namespace native_cutscene_photo_key
{
struct TestAccess
{
    static void stop(Runtime &runtime)
    {
        auto *site=reinterpret_cast<void *>(runtime.base_+Runtime::query_rva);
        MH_DisableHook(site);MH_RemoveHook(site);Runtime::instance_=nullptr;
        site=reinterpret_cast<void *>(runtime.base_+Runtime::availability_rva);
        MH_DisableHook(site);MH_RemoveHook(site);
    }
};
}
int main()
{
    const auto image=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x4000000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    require(image!=0,"isolated image allocated");
    bytes(image+0x1837CD0,{0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x6C,0x24,0x18,0x56,0x57,0x41,0x56,0x41,0x5E,0x5F,0x5E,0x48,0xB8});
    put(image+0x1837CE4,reinterpret_cast<std::uintptr_t>(&original));bytes(image+0x1837CEC,{0xFF,0xE0});
    bytes(image+0xC14C04,{0xE8,0xC7,0x30,0xC2,0,0x84,0xC0,0x0F,0x85,0xEC,0x01,0,0});
    bytes(image+0xC14CB2,{0xE8,0x19,0x30,0xC2,0,0x84,0xC0,0x0F,0x85,0x3E,0x01,0,0});
    bytes(image+0xC151EF,{0xE8,0x0C,0x29,0,0,0xEB,0x05});bytes(image+0xC15217,{0xE8,0x84,0x41,0,0,0xEB,0x07});
    bytes(image+0xC17B00,{0x48,0x8B,0xC4,0x48,0x89,0x58,0x08,0x48,0x89,0x70,0x10,0x48,0x89,0x78,0x20,0x48,0xB8});
    put(image+0xC17B11,reinterpret_cast<std::uintptr_t>(&available));bytes(image+0xC17B19,{0xFF,0xE0});
    bytes(image+0xC15203,{0x84,0xC0,0x0F,0x45,0xD1,0x38,0x15,0x7E,0xD3,0x2A,0x03});
    bytes(image+0xC15F37,{0xE8,0x94,0x1D,0xC2,0,0x84,0xC0,0x0F,0x84,0xB9,0,0,0});
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(image),0x4000000);
    native_cutscene_photo_key::Runtime runtime;
    require(!runtime.install(image,false),"unknown executable rejected");
    bytes(image+0xC15217,{0x90});require(!runtime.install(image,true),"foreign native entry patch rejected");
    bytes(image+0xC15217,{0xE8});require(runtime.install(image,true),"exact guarded input hook installs");
    caller(image+0xC14C04,image+0x1837CD0);caller(image+0xC14CB2,image+0x1837CD0);
    caller(image+0xC15F37,image+0x1837CD0);caller(image+0xC151EF,image+0xC17B00);
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(image),0x4000000);
    using Query=bool (*)(void *,std::uint32_t,std::uint8_t);
    const auto entry=reinterpret_cast<Query>(image+0xC14CAE),alternate=reinterpret_cast<Query>(image+0xC14C00);
    const auto unrelated=reinterpret_cast<Query>(image+0x1837CD0);
    const auto press=[&](bool allowed=true,std::uint64_t focus=1)
    {runtime.prepare_update(allowed,false,focus,&cinematic);runtime.prepare_update(allowed,true,focus,&cinematic);};
    require(runtime.ready()&&!runtime.requested(),"shortcut starts off");
    press();require(!entry(nullptr,12,0)&&scene_reads==0,"off does not inspect cutscenes or open Photo");
    runtime.request(true);runtime.prepare_update(true,true,1,&cinematic);
    require(!entry(nullptr,12,0),"enabling with Space held requires release");
    press();const auto before=native_calls;
    require(entry(reinterpret_cast<void *>(0x1234),0x5678,3),"fresh cutscene Space enters via native input query");
    require(native_calls==before+1&&seen_context==reinterpret_cast<void *>(0x1234)&&seen_action==0x5678&&seen_mode==3,"original query and all arguments preserved");
    require(!entry(nullptr,0,0),"one press consumed once");
    const auto reads=scene_reads;runtime.prepare_update(true,true,1,&cinematic);
    require(!entry(nullptr,0,0)&&scene_reads==reads,"held key neither reopens nor rereads scene");
    press();require(!unrelated(nullptr,0,0)&&alternate(nullptr,0,0),"unrelated callers bypass and alternate native entry consumes");
    press();bool foreign_result=true;std::thread worker([&]{foreign_result=entry(nullptr,0,0);});worker.join();
    require(!foreign_result&&entry(nullptr,0,0),"request belongs only to scheduled native update thread");
    press();runtime.finish_update();require(!entry(nullptr,0,0),"unused request expires with Photo update");
    for(auto state:std::array<std::optional<bool>,2>{false,std::nullopt})
    {scene=state;press();require(!entry(nullptr,0,0),"gameplay and unknown scene never open Photo");}
    scene=true;press(false);require(!entry(nullptr,0,0),"overlay or foreground input block respected");
    runtime.prepare_update(true,true,1,&cinematic);require(!entry(nullptr,0,0),"closing overlay while held cannot synthesize press");
    runtime.prepare_update(true,false,1,&cinematic);runtime.prepare_update(true,true,2,&cinematic);
    require(!entry(nullptr,0,0),"focus generation change discards press");
    press(true,2);require(entry(nullptr,0,0),"fresh release after focus recovery works");
    put(image+0x3EC29E1,std::uint8_t{1});press(true,2);require(!entry(nullptr,0,0),"native menu blocks shortcut");
    put(image+0x3EC29E1,std::uint8_t{0});put(image+0x3EC258C,std::uint8_t{1});
    const auto active_reads=scene_reads;press(true,2);
    require(!entry(nullptr,0,0)&&scene_reads==active_reads,"inside Photo leaves Space entirely to playback");
    put(image+0x3EC258C,std::uint8_t{0});runtime.prepare_update(true,true,2,&cinematic);
    require(!entry(nullptr,0,0),"exiting Photo while holding Space cannot reopen it");
    press(true,2);runtime.request(false);require(!entry(nullptr,0,0),"turning option off cancels an unconsumed press");
    // A native cinematic slot can be transiently unpublished. Retain only
    // this same held key for less than 100 ms; never replay an accepted entry.
    runtime.request(true);
    const auto update_retry=[&](bool down,bool allowed=true,std::uint64_t focus=2)
    {runtime.prepare_update(allowed,down,focus,&cinematic,&clock_milliseconds);};
    const auto unknown_press=[&]
    {scene=std::nullopt;update_retry(false);update_retry(true);require(!entry(nullptr,0,0),"unknown scene still fails closed");runtime.after_update();};
    unknown_press();scene=true;test_milliseconds+=16;update_retry(true);
    require(entry(nullptr,0,0),"same held press survives a transient cinematic publication gap");
    runtime.after_update();const auto resolved_reads=scene_reads;
    update_retry(true);require(!entry(nullptr,0,0)&&scene_reads==resolved_reads,"accepted retry cannot repeat while held");
    unknown_press();scene=true;update_retry(false);update_retry(true);
    require(entry(nullptr,0,0),"release cancels retry and next fresh press works");runtime.after_update();
    unknown_press();scene=true;test_milliseconds+=100;const auto expired_reads=scene_reads;update_retry(true);
    require(!entry(nullptr,0,0)&&scene_reads==expired_reads,"expired held retry does not inspect or enter scene");
    unknown_press();scene=true;update_retry(true,false);update_retry(true);
    require(!entry(nullptr,0,0),"overlay blocks and cancels a retry even after closing");
    unknown_press();scene=true;update_retry(true,true,3);update_retry(true,true,3);
    require(!entry(nullptr,0,0),"focus change cancels retry until a fresh release");
    // Move test focus back while released, then create a new eligible press.
    unknown_press();scene=true;put(image+0x3EC29E1,std::uint8_t{1});update_retry(true);
    put(image+0x3EC29E1,std::uint8_t{0});update_retry(true);
    require(!entry(nullptr,0,0),"native menu cancels retry until release");
    unknown_press();scene=false;update_retry(true);scene=true;update_retry(true);
    require(!entry(nullptr,0,0),"known gameplay cancels rather than waiting for a future cutscene");
    unknown_press();scene=true;runtime.select(native_cutscene_photo_key::Runtime::Action::hidden_pause);update_retry(true);
    require(!entry(nullptr,0,0),"changing Space action cancels pending retry");
    runtime.request(true);unknown_press();scene=true;test_milliseconds-=1;update_retry(true);
    require(!entry(nullptr,0,0),"clock rollback rejects stale retry");test_milliseconds+=1;
    unknown_press();scene=true;put(image+0x3EC258C,std::uint8_t{1});update_retry(true);
    put(image+0x3EC258C,std::uint8_t{0});update_retry(true);
    require(!entry(nullptr,0,0),"intervening native Photo entry cannot leave delayed Space entry");
    unknown_press();scene=true;put(image+0x3EC258C,std::uint8_t{1});runtime.after_update();
    put(image+0x3EC258C,std::uint8_t{0});update_retry(true);
    require(!entry(nullptr,0,0),"native F6 observed after update cancels retry even if it exits before the next prepare");
    runtime.request(false);
    original_result=true;require(entry(nullptr,0,0)&&unrelated(nullptr,0,0),"native F6 and other native inputs still work when shortcut off");
    original_result=false;
    using Action=native_cutscene_photo_key::Runtime::Action;
    const auto hide=reinterpret_cast<Query>(image+0xC15F33);
    using Availability=bool (*)(std::uintptr_t,void *,std::uint8_t *,std::uintptr_t);
    const auto availability=reinterpret_cast<Availability>(image+0xC151EB);
    const auto unrelated_availability=reinterpret_cast<Availability>(image+0xC17B00);
    runtime.request(true);runtime.select(Action::hidden_pause);
    require(runtime.pause_requested()&&!runtime.requested(),"hidden pause atomically disables visible Photo shortcut");
    press(true,2);require(entry(nullptr,0,0),"hidden Space enters real Photo Mode");
    require(!runtime.owns_hidden_session(),"press alone does not establish a session");
    runtime.after_update();require(!runtime.owns_hidden_session(),"native rejected entry never owns session");
    press(true,2);require(entry(nullptr,0,0),"new hidden entry after failed native eligibility");
    put(image+0x3EC258C,std::uint8_t{1});put(image+0x3EC258D,std::uint8_t{1});
    bool foreign_hide=true;std::thread hider([&]{foreign_hide=hide(nullptr,0,0);});hider.join();
    require(!foreign_hide&&hide(nullptr,0,0),"native hide request belongs only to current update thread");
    require(!hide(nullptr,0,0),"hide input injected once");
    put(image+0x3EC258D,std::uint8_t{0});runtime.after_update();
    require(runtime.owns_hidden_session(),"actual hidden Photo entry establishes ownership");
    runtime.prepare_update(true,true,2,&cinematic);
    require(availability(0,nullptr,nullptr,0),"opening held Space cannot exit hidden Photo");
    runtime.prepare_update(true,false,2,&cinematic);
    original_result=true;require(hide(nullptr,0,0),"later real H can reveal options");original_result=false;
    runtime.prepare_update(true,true,2,&cinematic);
    bool foreign_exit=false;std::thread exiting([&]{foreign_exit=availability(0,nullptr,nullptr,0);});exiting.join();
    std::uint8_t reason=0;const auto calls=availability_calls;
    require(foreign_exit&&unrelated_availability(0,nullptr,nullptr,0),"foreign thread and unrelated caller cannot consume exit");
    require(!availability(0,nullptr,&reason,0)&&reason==7&&availability_calls==calls+2,"Space reaches native exit while preserving availability side effects");
    require(availability(0,nullptr,nullptr,0),"exit request consumed once");
    // Refused normal exit remains frozen and can be retried with another press.
    runtime.after_update();require(runtime.owns_hidden_session(),"refused exit preserves session contract");
    press(false,2);require(availability(0,nullptr,nullptr,0),"overlay blocks hidden resume");
    put(image+0x3EC29E1,std::uint8_t{1});press(true,2);
    require(availability(0,nullptr,nullptr,0),"native menu blocks hidden resume");put(image+0x3EC29E1,std::uint8_t{0});
    runtime.request(true);require(runtime.requested()&&!runtime.pause_requested(),"visible Photo selection disables hidden preference");
    press(true,2);require(availability(0,nullptr,nullptr,0)&&!runtime.owns_hidden_session(),"visible Photo selection restores normal playback without native exit");
    require(*reinterpret_cast<std::uint8_t *>(image+0x3EC258C)==1,"preference change keeps Photo session open");
    put(image+0x3EC258C,std::uint8_t{0});runtime.after_update();
    runtime.select(Action::hidden_pause);press(true,2);require(entry(nullptr,0,0),"next hidden session can enter after handoff");
    put(image+0x3EC258C,std::uint8_t{1});runtime.after_update();
    require(runtime.owns_hidden_session(),"new hidden session owns exit");
    press(true,2);runtime.select(Action::disabled);
    require(availability(0,nullptr,nullptr,0),"disabling both cancels a queued native exit");
    runtime.prepare_update(true,false,2,&cinematic);
    require(!runtime.owns_hidden_session()&&!hide(nullptr,0,0),"both off retires hidden ownership and pending hide");
    press(true,2);require(availability(0,nullptr,nullptr,0),"Space after both off no longer restores cutscene camera");
    require(*reinterpret_cast<std::uint8_t *>(image+0x3EC258C)==1,"ordinary playback retains current Photo camera session");
    runtime.select(Action::hidden_pause);press(true,2);
    require(!runtime.owns_hidden_session()&&availability(0,nullptr,nullptr,0),"reenabling hidden preference does not adopt an existing ordinary session");
    put(image+0x3EC258C,std::uint8_t{0});runtime.after_update();
    require(!runtime.owns_hidden_session(),"native exit retires ownership");
    runtime.select(Action::hidden_pause);original_result=true;press(true,2);require(entry(nullptr,0,0),"native F6 wins simultaneous input");
    put(image+0x3EC258C,std::uint8_t{1});runtime.after_update();
    require(!runtime.owns_hidden_session(),"manual F6 Photo keeps ordinary playback behavior");
    original_result=false;put(image+0x3EC258C,std::uint8_t{0});
    runtime.select(native_cutscene_photo_key::Runtime::Action::disabled);
    require(!runtime.requested()&&!runtime.pause_requested(),"both checkboxes can be disabled");
    using MenuStatus=native_cutscene_photo_key::Runtime::MenuStatus;
    const auto menu_update=[&](bool foreground=true,std::uint64_t focus=2)
    {runtime.prepare_update(false,false,focus,&cinematic,&clock_milliseconds,foreground);};
    require(runtime.request_from_menu(true,2,test_milliseconds),"menu queues entry while Space options are off");
    require(!runtime.request_from_menu(false,2,test_milliseconds),"pending intent cannot be overwritten");
    const auto menu_scene_reads=scene_reads;
    menu_update();require(!runtime.photo_active(),"menu checkbox reflects actual state before native entry");
    foreign_result=true;std::thread menu_worker([&]{foreign_result=entry(nullptr,0,0);});menu_worker.join();
    require(!foreign_result&&entry(nullptr,0,0),"menu intent enters only on native update thread with overlay open");
    put(image+0x3EC258C,std::uint8_t{1});put(image+0x3EC258D,std::uint8_t{1});
    require(hide(nullptr,0,0),"menu entry hides native UI through native H handling");
    put(image+0x3EC258D,std::uint8_t{0});runtime.after_update();
    require(runtime.photo_active()&&runtime.menu_status()==MenuStatus::idle,"menu confirms actual native entry");
    require(!runtime.owns_hidden_session()&&runtime.action()==Action::disabled&&scene_reads==menu_scene_reads,
        "menu entry preserves Space preference and ordinary playback without cinematic polling");
    menu_update();original_result=true;require(hide(nullptr,0,0),"later H retains normal toggle behavior after menu entry");
    original_result=false;runtime.after_update();
    require(runtime.request_from_menu(false,2,test_milliseconds),"menu queues normal exit");menu_update();
    require(!availability(0,nullptr,nullptr,0),"menu exit uses guarded normal native exit path");
    runtime.after_update();require(runtime.photo_active()&&runtime.menu_status()==MenuStatus::unavailable,
        "refused exit keeps checkbox checked and reports refusal");
    require(runtime.request_from_menu(false,2,test_milliseconds),"refused exit can be retried explicitly");menu_update();
    require(!availability(0,nullptr,nullptr,0),"retry reaches native exit");
    put(image+0x3EC258C,std::uint8_t{0});runtime.after_update();
    require(!runtime.photo_active()&&runtime.menu_status()==MenuStatus::idle,"completed exit unchecks menu");
    require(runtime.request_from_menu(true,2,test_milliseconds),"queue declined entry");menu_update();
    require(entry(nullptr,0,0),"entry remains native eligibility dependent");runtime.after_update();
    require(!runtime.photo_active()&&runtime.menu_status()==MenuStatus::unavailable,"declined native entry never claims Photo active");
    menu_update();require(!entry(nullptr,0,0)&&!hide(nullptr,0,0),"declined entry leaves no later input or hide request");runtime.after_update();
    for(unsigned issue=0;issue<4;++issue)
    {
        require(runtime.request_from_menu(true,2,test_milliseconds),"queue bounded menu cancellation fixture");
        if(issue==1)test_milliseconds+=2001;
        if(issue==2)put(image+0x3EC29E1,std::uint8_t{1});
        menu_update(issue!=0,issue==3?3:2);
        require(!entry(nullptr,0,0)&&runtime.menu_status()==MenuStatus::unavailable,
            "foreground loss, timeout, native menu and changed focus discard menu intent");
        put(image+0x3EC29E1,std::uint8_t{0});runtime.after_update();
        menu_update();require(!entry(nullptr,0,0),"cancelled menu action cannot reopen later");runtime.after_update();
    }
    require(runtime.request_from_menu(true,2,test_milliseconds),"queue concurrent native F6 fixture");
    menu_update();original_result=true;require(entry(nullptr,0,0),"simultaneous real F6 retains native result");
    original_result=false;put(image+0x3EC258C,std::uint8_t{1});put(image+0x3EC258D,std::uint8_t{1});
    require(!hide(nullptr,0,0),"real F6 retains ordinary visible menu behavior");runtime.after_update();
    put(image+0x3EC258C,std::uint8_t{0});runtime.after_update();
    // Real playback key policy starts disarmed on native Photo entry. The
    // opening Space must preserve entry's pause until a later release/press.
    photo_playback::FreshKeyPress playback;
    require(!playback.update(false,true,false),"playback key inactive before Photo");
    require(!playback.update(true,true,true)&&!playback.update(true,true,true),"opening or held Space cannot resume new Photo session");
    require(!playback.update(true,true,false)&&playback.update(true,true,true),"next separate press can resume normally");
    native_cutscene_photo_key::TestAccess::stop(runtime);VirtualFree(reinterpret_cast<void *>(image),0,MEM_RELEASE);
    std::printf("Cutscene Photo key: %u native hook, input isolation and paused-entry checks passed\n",checks);
}
