#include "../src/pose_editor_camera_input.hpp"
#include <cstdio>
#include <cstdlib>
using namespace pose_editor_camera;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
int main()
{
    for(unsigned flags=0;flags<32;++flags)
        CHECK(viewport_available(flags&1,flags&2,flags&4,flags&8,flags&16)==(flags==1));
    Channel c;
    Input i;i.owned=i.allowed=true;i.motion=Motion::pan;i.epoch=3;i.focus=9;i.time_ms=100;
    i.x=10;i.y=-4;i.forward=1;i.pan_metres_per_pixel=.002f;
    c.publish(i);auto out=c.consume(100,9,3);
    CHECK(out.owned&&out.allowed&&out.x==0&&out.y==0&&out.forward==1);
    i.time_ms=110;c.publish(i);i.time_ms=120;c.publish(i);
    out=c.consume(120,9,3);CHECK(out.x==20&&out.y==-8); // render faster than game callbacks
    out=c.consume(125,9,3);CHECK(out.x==0&&out.y==0&&out.forward==1); // game faster than render
    out=c.consume(371,9,3);CHECK(out.owned&&!out.allowed&&out.forward==0&&out.motion==Motion::none);
    i.time_ms=500;c.publish(i);out=c.consume(500,9,3);CHECK(out.x==0); // no stale motion after a render stall
    i.time_ms=510;c.publish(i);out=c.consume(510,10,3);CHECK(!out.allowed&&out.x==0);
    out=c.consume(510,9,4);CHECK(!out.allowed&&out.forward==0); // another actor/pose epoch
    i.focus=10;i.time_ms=520;c.publish(i);out=c.consume(520,10,3);CHECK(out.allowed&&out.x==0);
    i.time_ms=530;c.publish(i);out=c.consume(529,10,3);CHECK(!out.allowed); // clock cannot run backwards
    i.motion=Motion::look;i.time_ms=540;c.publish(i);out=c.consume(540,10,3);CHECK(out.x==0);
    i.time_ms=550;c.publish(i);out=c.consume(550,10,3);CHECK(out.x==10&&out.motion==Motion::look);
    i.allowed=false;i.time_ms=560;c.publish(i);out=c.consume(560,10,3);CHECK(!out.allowed&&out.x==0&&out.forward==0);
    i.allowed=true;i.time_ms=570;c.publish(i);out=c.consume(570,10,3);CHECK(out.x==0); // end limb drag
    i.x=NAN;i.time_ms=580;c.publish(i);out=c.consume(580,10,3);CHECK(!out.allowed);
    i.x=10;i.time_ms=590;c.publish(i);out=c.consume(590,10,3);CHECK(out.allowed&&out.x==0);
    i.motion=Motion::raw_look;i.x=i.y=0;i.time_ms=600;c.publish(i);
    out=c.consume(600,10,3);CHECK(out.allowed&&out.motion==Motion::raw_look); // one mouse source at a time
    c.publish({});out=c.consume(601,10,3);CHECK(!out.owned); // ordinary camera regains input when editor hidden
    std::printf("PASS: %u editor camera ownership, frame rate, focus, expiry and invalid-input checks\n",checks);
}
