#include "../src/native_player_placement.hpp"
#include "native_cloth_seek_fixture.hpp"
#include "character_transform.fixture.hpp"
#include <cstdio>
#include <memory>
#include <limits>

using namespace native_cloth_test;
using Matrix=character_transform::Matrix;
using Controls=character_transform::Controls;
using Vec4=native_player_placement::Vec4;
using Status=native_player_placement::Status;
static unsigned position_calls=0,rotation_calls=0,publish_calls=0;
static Vec4 last_position{},last_rotation{};
static void set_position(void *,const Vec4 *v){++position_calls;last_position=*v;}
static void set_rotation(void *,const Vec4 *v){++rotation_calls;last_rotation=*v;}
static void publish(void *){++publish_calls;}
static bool allowed(){return true;}
static bool revoked(){return false;}
template<class T>static T get(std::uintptr_t at){T v{};std::memcpy(&v,reinterpret_cast<void *>(at),sizeof(v));return v;}
static void executable(std::uintptr_t at)
{
    DWORD previous=0;
    require(VirtualProtect(reinterpret_cast<void *>(at&~std::uintptr_t{0xFFF}),0x1000,PAGE_EXECUTE_READ,&previous)!=0,
        "private fixture page becomes executable");
}
static void native_stub(std::uintptr_t at,void *fn)
{
    put(at,std::uint16_t{0xB848});put(at+2,reinterpret_cast<std::uintptr_t>(fn));put(at+10,std::uint16_t{0xE0FF});
}
namespace native_player_placement
{
struct RuntimeTestAccess
{
    static void configure(Runtime &r,Fixture &f,cloth_pose::Runtime &cloth)
    {
        r.base_=f.base;r.cloth_=&cloth;r.ready_=true;Runtime::instance_=&r;
        native_character_refresh::RuntimeTestAccess::prepare_queue(r.refresh_,f.base);
        require(MH_Initialize()==MH_OK,"initialize isolated root hook");
        require(MH_CreateHook(reinterpret_cast<void *>(f.base+layout::set_matrix),
            reinterpret_cast<void *>(&Runtime::matrix_hook),reinterpret_cast<void **>(&r.set_matrix_))==MH_OK,
            "prepare exact native root setter detour");
        require(MH_EnableHook(reinterpret_cast<void *>(f.base+layout::set_matrix))==MH_OK,"enable native root setter detour");
    }
    static auto ticket(Runtime &r)
    {
        r.synchronize(r.owner_,r.epoch_,allowed);
        require(r.refresh_.pending(&r),"actual native publication queues one complete movement cohort");
        const auto t=native_character_refresh::RuntimeTestAccess::queued_cohort(r.refresh_);
        require(t.client==&r&&t.count==1&&t.epoch==r.epoch_,"one owner is refreshed in its own scheduler category");
        return t;
    }
    static bool commit(Runtime &r,const native_character_refresh::CohortTicket &t){return Runtime::commit_ticket(&r,t);}
    static void after(Runtime &r,const native_character_refresh::CohortTicket &t)
    {
        native_character_refresh::CohortCompletion c{};c.committed=true;c.completed.fill(t.count);
        Runtime::after_ticket(&r,t,c);
        // The isolated callback driver has no native scheduler return. Retire
        // its queued fixture entry before requesting the next category.
        r.refresh_.cancel(&r);
    }
    static void gameplay(Runtime &r){r.restore_on_resume_=false;}
};
}

static void math_cases()
{
    Matrix baseline{};baseline.values[12]=100;baseline.values[13]=-20;baseline.values[14]=300;
    Matrix out{};require(character_transform::compose(baseline,{},out)&&out==baseline,"zero transform is bit-exact");
    for(unsigned axis=0;axis<3;++axis)
    {
        Controls c{};c.translation[axis]=5000;c.rotation[axis]=90;
        require(character_transform::compose(baseline,c,out),"unrestricted finite translation and rotation accepted");
        for(unsigned i=0;i<3;++i)require(out.values[12+i]==baseline.values[12+i]+c.translation[i],"rotation never orbits a distant world origin");
        for(unsigned column=0;column<3;++column)
        {
            double length=0;for(unsigned row=0;row<3;++row)length+=double(out.values[column*4+row])*out.values[column*4+row];
            require(std::abs(length-1)<.000001,"rotation preserves limb distances and scale");
        }
        Matrix repeated{};require(character_transform::compose(baseline,c,repeated)&&repeated==out,"controls are absolute offsets, never accumulated");
        c.rotation[axis]+=360*1000;require(character_transform::compose(baseline,c,repeated)&&repeated==out,"multiple turns retain the same orientation");
    }
    auto unchanged=out;Controls bad{};bad.rotation[1]=NAN;
    require(!character_transform::compose(baseline,bad,out)&&out==unchanged,"invalid control changes no output");
    auto invalid=baseline;invalid.values[0]=0;
    require(!character_transform::compose(invalid,{},out)&&out==unchanged,"degenerate root rejected");
    bad={};bad.translation[0]=std::numeric_limits<float>::infinity();
    require(!character_transform::compose(baseline,bad,out),"infinite destination rejected");
}

int main()
{
    math_cases();auto f=std::make_unique<Fixture>();
    std::array<std::array<std::uint8_t,0x80>,6> animation{};
    for(unsigned i=0;i<6;++i)
    {
        const auto data=ptr(f->pool)+i*0x380;
        put(ptr(f->actors[i])+0x1A0,ptr(animation[i]));put(ptr(animation[i])+0x20,data);put(data+0x10,ptr(animation[i]));
    }
    put(f->base+0x3EEBE80,ptr(f->indirect[0]));put(f->base+0x3EEBE88,std::uint32_t{10});
    put(ptr(f->actors[0])+0x170,std::uint32_t{0x3F334972});put(ptr(f->hierarchy[0])+4,std::uint32_t{0x4B0F5DE3});
    auto &code=character_transform_fixture::native_set_matrix;
    std::memcpy(reinterpret_cast<void *>(f->base+native_player_placement::layout::set_matrix),code.data(),code.size());
    // Only native root cache invalidation's bitset clear is stubbed. Both
    // actual matrix writes and its update_cache branches execute unchanged.
    put(f->base+0x160D8E0,std::uint8_t{0xC3});executable(f->base+0x160D8E0);
    native_stub(f->base+native_player_placement::layout::set_position,reinterpret_cast<void *>(&set_position));
    native_stub(f->base+native_player_placement::layout::set_rotation,reinterpret_cast<void *>(&set_rotation));
    native_stub(f->base+native_player_placement::layout::publish_player,reinterpret_cast<void *>(&publish));
    for(const auto &s:native_player_placement::layout::signatures)executable(f->base+s.rva);
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(f->base),0x7047000);
    cloth_pose::Runtime cloth;require(cloth.initialize(f->base),"isolated attachment observer");cloth_pose::NativeSeekTestAccess::install(cloth);
    auto runtime=std::make_unique<native_player_placement::Runtime>();using Access=native_player_placement::RuntimeTestAccess;
    Access::configure(*runtime,*f,cloth);
    const native_player_placement::OwnerIdentity owner{ptr(f->indirect[0]),ptr(f->actors[0]),ptr(animation[0]),ptr(f->pool),ptr(f->skeleton[0]),ptr(f->hierarchy[0]),10};
    runtime->synchronize(owner,7,allowed);require(runtime->snapshot().available,"frozen cutscene/unknown scene still allows positioning");
    const auto before_pool=f->pool;const auto before_cache=f->cache;const auto before_children=f->child_cache;
    Controls c{{30,200,-80},{25,90,-10}};
    require(runtime->request_controls(c,7),"whole-character six-axis intent accepted");
    require(f->pool==before_pool&&!std::memcmp(f->cache.data(),before_cache.data(),sizeof(before_cache))&&
        !std::memcmp(f->child_cache.data(),before_children.data(),sizeof(before_children))&&!position_calls,
        "UI submission changes no native root, animation, pose or attachment state");
    require(!runtime->request_controls(c,6)&&!runtime->request({NAN,0,0,0},7),"stale session and non-finite destination rejected");
    auto ticket=Access::ticket(*runtime);auto invalid=ticket;invalid.count=5;
    require(!Access::commit(*runtime,invalid)&&f->pool==before_pool,"oversize cohort rejected before mutation");
    invalid=ticket;invalid.owners[0].generation++;
    require(!Access::commit(*runtime,invalid)&&f->pool==before_pool,"one recycled attachment rejects the whole commit");
    require(Access::commit(*runtime,ticket),"parent commits in its native category");
    Matrix expected{};require(character_transform::compose({},c,expected),"expected full-figure transform");
    require(get<Matrix>(ptr(f->pool)+0x1C0)==expected&&get<Matrix>(ptr(f->pool)+0x380+0x1C0)==Matrix{},
        "parent publication does not mutate an attachment from another category");
    for(unsigned i=1;i<4;++i)
    {
        Access::after(*runtime,ticket);
        require(runtime->snapshot().pending&&runtime->snapshot().status==Status::dispatched,"partial category completion is pending, never reported as success");
        ticket=Access::ticket(*runtime);
        require(ticket.owners[0].data==ptr(f->pool)+i*0x380,"parent-first category sequence preserves exact child identity");
        require(Access::commit(*runtime,ticket),"child commits only in its own native category");
    }
    for(unsigned i=0;i<4;++i)require(get<Matrix>(ptr(f->pool)+i*0x380+0x1C0)==expected,"body, hair and necklace receive exact root");
    auto allowed_changes=before_pool;
    for(unsigned i=0;i<4;++i)std::memcpy(allowed_changes.data()+i*0x380+0x1C0,&expected,sizeof(expected));
    require(f->pool==allowed_changes&&!std::memcmp(f->cache.data(),before_cache.data(),sizeof(before_cache))&&
        !std::memcmp(f->child_cache.data(),before_children.data(),sizeof(before_children)),
        "native root commit changes no other bytes, including pose/finger/face inputs");
    const auto setter=reinterpret_cast<void (*)(void *,const Matrix *,bool)>(f->base+native_player_placement::layout::set_matrix);
    Matrix native{};native.values[12]=-12;
    setter(reinterpret_cast<void *>(ptr(f->pool)),&native,false);
    require(get<Matrix>(ptr(f->pool)+0x1C0)==expected,"native frame publication cannot overwrite photo transform");
    setter(reinterpret_cast<void *>(ptr(f->pool)+5*0x380),&native,false);
    require(get<Matrix>(ptr(f->pool)+5*0x380+0x1C0)==native,"unrelated actor passes through unchanged");
    put(ptr(f->pool)+0xF8,ptr(f->hierarchy[0]));setter(reinterpret_cast<void *>(ptr(f->pool)),&native,true);
    require(get<Matrix>(ptr(f->pool)+0x30)==expected,"original update_cache behavior remains intact");
    put(ptr(f->pool)+3*0x380+0x1C0,native);Access::after(*runtime,ticket);
    require(runtime->snapshot().status==Status::incomplete,"stale necklace cannot report completed movement");
    require(runtime->request_controls(c,7)&&runtime->snapshot().status==Status::queued,"failed destination can be retried without changing coordinates");
    setter(reinterpret_cast<void *>(ptr(f->pool)+3*0x380),&native,false);Access::after(*runtime,ticket);
    require(runtime->snapshot().status==Status::completed,"all four verified native outputs complete movement");
    require(!runtime->request_reattach(6),"stale recovery button cannot refresh another session");
    const auto recovery_pool=f->pool;const auto recovery_controls=runtime->snapshot().controls;
    require(runtime->request_reattach(7)&&runtime->snapshot().pending,"recovery explicitly refreshes even unchanged completed coordinates");
    require(runtime->snapshot().controls==recovery_controls&&f->pool==recovery_pool,"recovery intent preserves position and touches no game memory from UI");
    runtime->release();
    for(unsigned i=0;i<4;++i)require(get<Matrix>(ptr(f->pool)+i*0x380+0x1C0)==Matrix{},"cutscene release restores original root");
    require(!position_calls&&!rotation_calls&&!publish_calls,"cutscene release never changes native scene Locator");
    runtime->synchronize(owner,8,allowed);Access::gameplay(*runtime);
    require(runtime->request_controls(c,8),"next frozen session accepts controls");ticket=Access::ticket(*runtime);
    require(Access::commit(*runtime,ticket),"gameplay root commit");
    for(unsigned i=1;i<4;++i){Access::after(*runtime,ticket);ticket=Access::ticket(*runtime);require(Access::commit(*runtime,ticket),"gameplay attachment category commit");}
    Access::after(*runtime,ticket);runtime->release();
    require(position_calls==1&&rotation_calls==1&&publish_calls==1,"gameplay resumes via native Locator setters and publication, without teleport animation");
    require(last_position.x==30&&last_position.y==200&&last_position.z==-80,"exact requested destination retained for gameplay");
    const auto q=character_transform::orientation(c);
    require(std::abs(last_rotation.x-q.x)<.000001&&std::abs(last_rotation.w-q.w)<.000001,"gameplay receives requested world rotation");
    runtime->synchronize(owner,9,revoked);require(!runtime->snapshot().available,"revoked native publisher cannot reactivate controls");
    require(MH_DisableHook(MH_ALL_HOOKS)==MH_OK&&MH_Uninitialize()==MH_OK,"isolated hooks removed before fixture destruction");
    std::printf("PASS: %u whole-character math, native root hook, cohort, pose preservation and release checks. No live game changed.\n",checks);
}
