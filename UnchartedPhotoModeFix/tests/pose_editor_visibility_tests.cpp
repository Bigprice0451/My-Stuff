#include "../src/pose_editor_surface_visibility.hpp"
#include "../src/pose_editor_marker_layout.hpp"
#include "../src/pose_editor_surface.generated.hpp"
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <fstream>
using namespace pose_editor;
static unsigned checks=0;
#define CHECK(v) do{++checks;if(!(v)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#v);std::exit(1);}}while(false)
static void surface_cases()
{
    using namespace surface;
    // A torso plane with another independently skinned arm in front of it.
    const std::array<Vertex,6> vertices{{{{-1,-1,2},0,1},{{1,-1,2},1,1},{{0,1,2},2,1},
        {{-.5f,-.5f,1},3,1},{{.5f,-.5f,1},4,1},{{0,.5f,1},5,1}}};
    const std::array<Influence,6> weights{{{0,1},{0,1},{0,1},{1,1},{1,1},{1,1}}};
    const std::array<Triangle,2> triangles{{{{0,1,2},0},{{3,4,5},6}}};
    const std::array<Node,3> nodes{{{0,0,1,2},{0,1,0,0},{1,1,0,0}}};
    const Affine identity{{1,0,0,0,0,1,0,0,0,0,1,0}};const std::array<Affine,2> inverse{{identity,identity}};
    Visibility visibility({vertices,weights,triangles,nodes,inverse});Frame frame;
    const auto root=eye_gaze::identity();std::copy(std::begin(root.values),std::end(root.values),frame.object.begin());
    for(unsigned b=0;b<2;++b){frame.present[b]=true;auto &s=frame.solved[b];s={1,0,0,0,0,1,0,0,0,0,1,0,1,1,1,0};}
    CHECK(visibility.update(frame));CHECK(visibility.triangles()==2);
    CHECK(!visibility.visible({0,0,0},{0,0,2.1f},1)); // Arm hides torso.
    CHECK(visibility.visible({0,0,0},{0,0,1.1f},1u<<6)); // Own skin does not hide its pivot.
    CHECK(!visibility.visible({0,0,4},{0,0,1.1f},1u<<6)); // Torso hides arm from the reverse angle.
    CHECK(visibility.visible({0,0,4},{0,0,2.1f},1));
    CHECK(visibility.visible({0,0,0},{0,0,.5f},1)); // Geometry beyond the control does not hide it.
    CHECK(visibility.visible({3,0,0},{3,0,4},1));
    auto refits=visibility.refits();CHECK(visibility.update(frame)&&visibility.refits()==refits);
    frame.solved[1][3]=3;CHECK(visibility.update(frame)); // Moving arm exposes torso immediately.
    CHECK(visibility.visible({0,0,0},{0,0,2.1f},1));
    frame.object[12]=20;CHECK(visibility.update(frame));
    CHECK(visibility.visible({20,0,0},{20,0,2.1f},1)); // Whole-character translation.
    frame.solved[1][3]=0;CHECK(visibility.update(frame));
    CHECK(!visibility.visible({20,0,0},{20,0,2.1f},1));
    frame.present[1]=false;CHECK(visibility.update(frame)&&visibility.triangles()==1);
    CHECK(visibility.visible({20,0,0},{20,0,2.1f},1)); // Never skin a missing helper using another joint.
    frame.object[0]=NAN;CHECK(!visibility.update(frame));CHECK(visibility.visible({0,0,0},{0,0,4},1));
}
static void layout_cases()
{
    using namespace marker_layout;const popup_layout::Rect viewport{0,0,800,600};
    std::array<Candidate,5> p{{{200,200,8,2,0,true},{203,203,8,3,0,true},
        {330,200,8,2,0,true},{100,100,8,2,0,false},{700,500,8,1,0,true}}};
    std::array<popup_layout::Rect,1> panels{{{680,480,100,80}}};
    auto result=arrange(p,viewport,panels);CHECK(result[0]&4);CHECK(!result[1]);CHECK(result[2]&4);CHECK(!result[3]&&!result[4]);
    for(unsigned i=0;i<p.size();++i)for(int a=-2;a<=1;++a)if(result[i]&(1u<<(a+2)))
        for(unsigned j=i+1;j<p.size();++j)for(int b=-2;b<=1;++b)if(result[j]&(1u<<(b+2)))
            CHECK(!popup_layout::overlaps(bounds(p[i],a),bounds(p[j],b)));
    p[1].priority=2;result=arrange(p,viewport,panels);CHECK(result[1]==15);CHECK(!result[0]);
    p[1].x=400;p[1].y=300;result=arrange(p,viewport,panels);CHECK(result[0]&4);CHECK(result[1]==15);
    p[0].visible=false;result=arrange(p,viewport,panels);CHECK(!result[0]);
}
static void native_surface_cases(const char *path)
{
    using namespace surface;std::ifstream file(path,std::ios::binary);CHECK(bool(file));
    auto read=[&](auto &value){file.read(reinterpret_cast<char *>(&value),sizeof(value));CHECK(bool(file));};
    std::array<char,8> magic{};read(magic);CHECK(std::string_view(magic.data(),magic.size())=="CHLVIS01");
    Frame frame;read(frame.solved);read(frame.present);read(frame.object);std::uint32_t count=0;read(count);
    CHECK(count==728);Visibility visibility(data::mesh);
    const auto start=std::chrono::steady_clock::now();CHECK(visibility.update(frame));
    const auto skinned=std::chrono::steady_clock::now();CHECK(visibility.triangles()==54871);
    for(unsigned i=0;i<count;++i)
    {
        Vec3 origin{},target{};std::uint32_t mask=0;std::uint8_t expected=0;
        read(origin);read(target);read(mask);read(expected);
        const bool actual=visibility.visible(origin,target,mask);
        if(actual!=bool(expected))std::fprintf(stderr,"native visibility query %u expected %u actual %u\n",i,expected,unsigned(actual));
        CHECK(actual==bool(expected));
    }
    const auto queried=std::chrono::steady_clock::now();const auto refits=visibility.refits();
    for(unsigned i=0;i<1000;++i)CHECK(visibility.update(frame));CHECK(visibility.refits()==refits);
    std::printf("Native mesh: skin/refit %.3f ms; %u ray checks %.3f ms; idle frames reuse the mesh\n",
        std::chrono::duration<double,std::milli>(skinned-start).count(),count,
        std::chrono::duration<double,std::milli>(queried-skinned).count());
}
int main(int argc,char **argv)
{surface_cases();layout_cases();CHECK(argc==2);native_surface_cases(argv[1]);std::printf("PASS: %u surface visibility and marker overlap checks\n",checks);}
