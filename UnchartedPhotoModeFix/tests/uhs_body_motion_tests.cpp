// Feed the exact Godot samples to the port, then check every coordinate.
#include "../src/uhs_body_motion.hpp"
#include <fstream>
#include <iostream>
int main(int argc,char **argv) {
    if(argc!=2) return 2;
    std::ifstream input(argv[1]);
    chloe::BodyMotion motion;
    int on=0, frames=0;
    double hz=0, worst=0;
    while(input>>on>>hz) {
        chloe::Regions anchors{}, expected{};
        for(auto *group:{&anchors,&expected})
            for(auto &v:*group)
                if(!(input>>v.x>>v.y>>v.z)) return 3;
        const auto actual=motion.advance(on!=0,anchors,1.0/hz);
        for(size_t i=0;i<actual.size();++i)
            worst=std::max(worst,(actual[i]-expected[i]).length());
        ++frames;
    }
    std::cout<<frames<<" frames, largest vector error "<<worst<<" metres\n";
    return frames==360 && worst<.00001 ? 0 : 1;
}

