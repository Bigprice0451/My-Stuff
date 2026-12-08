#include "../src/native_photo_projection.hpp"
#include <cassert>
#include <iostream>
#include <limits>

int main()
{
    using namespace native_photo_projection;
    Snapshot s{};s.origin={4,-2,8};s.right={-1,0,0};s.up={0,1,0};s.forward={0,0,1};
    s.inverse_aspect=1440.0f/3440;s.horizontal_cotangent=.992248058f;
    unsigned checks=0;
    for(float angle:{0.0f,.25f,-1.5f,3.0f})
    {
        s.right={-std::cos(angle),-std::sin(angle),0};s.up={-std::sin(angle),std::cos(angle),0};
        for(float width:{1920.0f,3440.0f,3840.0f})
        for(float height:{1080.0f,1440.0f,2160.0f})
        {
            s.inverse_aspect=height/width;
            for(float x:{0.0f,.3f,.5f,1.0f})for(float y:{0.0f,.7f,1.0f})
            {
                std::array<float,2> pixel{x*width,y*height},projected{};Vec3 origin{},direction{},point{};
                assert(ray(s,pixel,width,height,origin,direction));
                for(unsigned i=0;i<3;++i)point[i]=origin[i]+3*direction[i];
                assert(project(s,point,width,height,projected));
                assert(std::fabs(projected[0]-pixel[0])<.003f&&std::fabs(projected[1]-pixel[1])<.003f);++checks;
            }
        }
    }
    std::array<float,2> unchanged{123,456};
    assert(!project(s,s.origin,3440,1440,unchanged)&&unchanged[0]==123);++checks;
    s.horizontal_cotangent=std::numeric_limits<float>::quiet_NaN();
    Vec3 a{1,2,3},b{4,5,6};assert(!ray(s,{0,0},3440,1440,a,b)&&b[0]==4);++checks;
    Runtime runtime;assert(!runtime.initialize(0,0,false));++checks;
    Snapshot untouched{};untouched.generation=999;
    assert(!runtime.read(untouched)&&untouched.generation==999);++checks;
    std::cout<<checks<<" projection math and fail-closed checks passed.\n";
}
