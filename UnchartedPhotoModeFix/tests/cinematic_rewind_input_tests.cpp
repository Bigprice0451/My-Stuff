#include "../src/cinematic_rewind_input.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

static unsigned checks=0;
static void require(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
int main()
{
    using namespace cinematic_rewind_input;
    Policy policy;Input in{7,1,true,true,false,false,true,false,true,false,false};
    auto step=[&]{in.now+=0.01;return policy.update(in);};
    in.tab_down=true;
    for(int i=0;i<5;++i)require(step().seek_seconds==0&&!policy.holding(),"held entry Tab cannot start reverse");
    in.tab_down=false;step();in.tab_down=true;
    auto a=step();require(a.pause&&!a.allow_space&&a.seek_seconds==0&&policy.holding(),"Tab requests native pause before reverse");
    in.playing=false;in.frozen=true;a=step();
    require(a.seek_seconds>0&&!a.pause&&!a.allow_space,"frozen owner allows first bounded reverse request");
    in.pending=true;
    for(int i=0;i<100;++i)require(step().seek_seconds==0,"never queue overlapping native work");
    in.pending=false;a=step();require(a.seek_seconds>=0.099f&&a.seek_seconds<=0.10001f,"slow work limits backlog to one tenth second");
    in.space_down=true;a=step();require(a.cancel&&!a.allow_space&&!policy.holding(),"Space stops reverse and does not resume clocks");
    for(int i=0;i<5;++i)require(step().seek_seconds==0&&!policy.holding(),"held Tab cannot immediately restart after Space");
    in.space_down=false;in.tab_down=false;step();in.tab_down=true;a=step();
    require(a.seek_seconds>0&&policy.holding(),"fresh release and press restarts reverse");
    in.tab_down=false;a=step();require(a.cancel&&!policy.holding()&&!a.allow_space,"Tab release leaves selected frame paused");
    in.tab_down=true;step();in.controls_allowed=false;a=step();
    require(a.cancel&&!policy.holding(),"opening overlay or losing focus stops reverse");
    in.controls_allowed=true;
    for(int i=0;i<5;++i)require(step().seek_seconds==0&&!policy.holding(),"held key across focus restoration remains disarmed");
    in.tab_down=false;step();in.tab_down=true;step();in.failed=true;a=step();
    require(a.cancel&&!policy.holding()&&a.seek_seconds==0,"native failure ends held reverse");
    in.failed=false;in.tab_down=false;step();in.tab_down=true;step();in.can_reverse=false;a=step();
    require(a.cancel&&!policy.holding(),"scene or lower-bound refusal ends reverse");
    in.tab_down=false;step();in.tab_down=true;a=step();require(!a.pause&&a.allow_space&&!policy.holding(),"unsupported gameplay Tab preserves playback");
    in.can_reverse=true;in.tab_down=false;step();in.tab_down=true;step();++in.epoch;a=step();
    require(a.cancel&&!policy.holding(),"new Photo context cannot inherit old reverse hold");
    in.tab_down=false;step();in.tab_down=true;step();in.now=std::numeric_limits<double>::quiet_NaN();a=policy.update(in);
    require(a.cancel&&!policy.holding()&&a.seek_seconds==0,"nonfinite clock never becomes native seek");
    in.now=10;in.tab_down=false;step();in.pending=true;in.space_down=true;a=step();
    require(a.cancel&&!a.allow_space,"Space while an old operation drains requests cancellation without thaw");
    in.pending=false;in.space_down=false;step();in.tab_down=true;step();policy.invalidate();
    require(!policy.holding()&&step().seek_seconds==0,"explicit focus generation invalidation requires fresh keys");
    std::printf("PASS: %u reverse input, pause ownership, bounded time, key/focus and drain checks.\n",checks);
}
