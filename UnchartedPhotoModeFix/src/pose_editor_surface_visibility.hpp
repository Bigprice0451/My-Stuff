#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>
#include "pose_editor_surface_types.hpp"
#include "eye_gaze_math.hpp"

namespace pose_editor::surface
{
// A copied native observation; no engine pointers or animation calls enter the
// visibility calculation. The observer validates owner, pose and edit revision.
struct Frame
{
    std::array<std::array<float,16>,651> solved{};
    std::array<bool,651> present{};
    std::array<float,16> object{};
};
inline Vec3 subtract(Vec3 a,Vec3 b){return a+b*-1.f;}
inline bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
inline Vec3 transform(const Affine &m,Vec3 p)
{
    const auto &v=m.values;
    return {v[0]*p.x+v[1]*p.y+v[2]*p.z+v[3],v[4]*p.x+v[5]*p.y+v[6]*p.z+v[7],v[8]*p.x+v[9]*p.y+v[10]*p.z+v[11]};
}
struct Box
{
    Vec3 low{INFINITY,INFINITY,INFINITY},high{-INFINITY,-INFINITY,-INFINITY};
    bool valid() const{return finite(low)&&finite(high)&&low.x<=high.x&&low.y<=high.y&&low.z<=high.z;}
    void add(Vec3 p)
    {low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};}
    void add(const Box &b){if(b.valid()){add(b.low);add(b.high);}}
};
inline bool intersects(Box box,Vec3 origin,Vec3 direction,float end)
{
    if(!box.valid())return false;
    float start=0;
    const std::array<float,3> o{origin.x,origin.y,origin.z},d{direction.x,direction.y,direction.z},
        low{box.low.x,box.low.y,box.low.z},high{box.high.x,box.high.y,box.high.z};
    for(unsigned a=0;a<3;++a)
    {
        if(std::abs(d[a])<1e-12f){if(o[a]<low[a]||o[a]>high[a])return false;continue;}
        float entry=(low[a]-o[a])/d[a],leave=(high[a]-o[a])/d[a];if(entry>leave)std::swap(entry,leave);
        start=std::max(start,entry);end=std::min(end,leave);if(start>end)return false;
    }
    return true;
}
inline float triangle_hit(Vec3 origin,Vec3 direction,Vec3 a,Vec3 b,Vec3 c)
{
    const auto ab=subtract(b,a),ac=subtract(c,a),p=free_camera::cross(direction,ac);
    const float det=free_camera::dot(ab,p);if(std::abs(det)<1e-12f)return INFINITY;
    const auto t=subtract(origin,a);const float u=free_camera::dot(t,p)/det;
    if(u<0||u>1)return INFINITY;
    const auto q=free_camera::cross(t,ab);const float v=free_camera::dot(direction,q)/det;
    if(v<0||u+v>1)return INFINITY;
    const float distance=free_camera::dot(ac,q)/det;return distance>.0001f?distance:INFINITY;
}

class Visibility
{
public:
    explicit Visibility(Mesh mesh):mesh_(mesh),points_(mesh.vertices.size()),vertex_valid_(mesh.vertices.size()),
        triangle_valid_(mesh.triangles.size()),boxes_(mesh.nodes.size()){}
    void invalidate(){ready_=false;}
    bool ready() const{return ready_;}
    std::size_t triangles() const{return valid_triangles_;}
    std::uint64_t refits() const{return refits_;}
    bool update(const Frame &frame)
    {
        if(ready_&&frame.present==last_.present&&frame.object==last_.object&&frame.solved==last_.solved)return true;
        ready_=false;
        if(mesh_.nodes.empty()||mesh_.inverse_bind.size()>frame.solved.size())return false;
        eye_gaze::Matrix object{};std::copy(frame.object.begin(),frame.object.end(),object.values);
        eye_gaze::Vec3 test{};if(!eye_gaze::inverse_point(object,{},test))return false;
        std::array<Affine,651> matrices{};std::array<bool,651> valid{};
        for(std::size_t b=0;b<mesh_.inverse_bind.size();++b)
        {
            if(!frame.present[b])continue;
            const auto &s=frame.solved[b];bool okay=true;
            for(float v:s)okay=okay&&std::isfinite(v)&&std::abs(v)<100000;
            if(!okay)continue;
            // Native OutputWorld scales columns, never translation. Retain
            // every procedural bone; substituting a parent changes the mesh.
            const auto &ib=mesh_.inverse_bind[b].values;auto &out=matrices[b].values;
            for(unsigned row=0;row<3;++row)for(unsigned col=0;col<4;++col)
            {
                float v=col==3?s[row*4+3]:0;
                for(unsigned k=0;k<3;++k)v+=s[row*4+k]*s[12+k]*ib[k*4+col];
                out[row*4+col]=v;
            }
            valid[b]=true;
        }
        for(std::size_t i=0;i<mesh_.vertices.size();++i)
        {
            const auto &v=mesh_.vertices[i];Vec3 p{};bool okay=v.count>0&&std::size_t(v.first)+v.count<=mesh_.influences.size();
            for(unsigned n=0;okay&&n<v.count;++n)
            {
                const auto &w=mesh_.influences[v.first+n];
                okay=w.bone<valid.size()&&valid[w.bone]&&std::isfinite(w.weight)&&w.weight>=0;
                if(okay)p=p+transform(matrices[w.bone],v.bind)*w.weight;
            }
            vertex_valid_[i]=okay&&finite(p);points_[i]=p;
        }
        valid_triangles_=0;
        for(std::size_t i=0;i<mesh_.triangles.size();++i)
        {
            bool okay=true;for(auto v:mesh_.triangles[i].indices)okay=okay&&v<points_.size()&&vertex_valid_[v];
            triangle_valid_[i]=okay;if(okay)++valid_triangles_;
        }
        for(std::size_t i=mesh_.nodes.size();i-->0;)
        {
            const auto &node=mesh_.nodes[i];Box box;
            if(node.count)
            {
                if(std::size_t(node.first)+node.count>mesh_.triangles.size())return false;
                for(unsigned t=node.first;t<node.first+node.count;++t)if(triangle_valid_[t])
                    for(auto vertex:mesh_.triangles[t].indices)box.add(points_[vertex]);
            }
            else
            {
                if(node.left<=i||node.right<=i||node.left>=boxes_.size()||node.right>=boxes_.size())return false;
                box.add(boxes_[node.left]);box.add(boxes_[node.right]);
            }
            boxes_[i]=box;
        }
        if(!boxes_[0].valid())return false;
        last_=frame;object_=object;ready_=true;++refits_;return true;
    }
    // Bone pivots are inside their own skin. The first hit may therefore be
    // their own anatomical region; a different foreground limb hides them.
    bool visible(Vec3 camera,Vec3 target,std::uint32_t own_regions) const
    {
        if(!ready_||!own_regions||!finite(camera)||!finite(target))return true;
        eye_gaze::Vec3 o{},t{};
        if(!eye_gaze::inverse_point(object_,{camera.x,camera.y,camera.z},o)||
           !eye_gaze::inverse_point(object_,{target.x,target.y,target.z},t))return true;
        const Vec3 origin{o.x,o.y,o.z},delta{t.x-o.x,t.y-o.y,t.z-o.z};
        const float length=std::sqrt(free_camera::dot(delta,delta));if(length<.0005f)return true;
        const Vec3 direction=delta*(1.f/length);float nearest=length-.0005f;int region=-1;
        std::array<std::uint32_t,64> stack{};std::size_t count=1;
        while(count)
        {
            const auto index=stack[--count];if(!intersects(boxes_[index],origin,direction,nearest))continue;
            const auto &node=mesh_.nodes[index];
            if(node.count)
            {
                for(unsigned i=node.first;i<node.first+node.count;++i)if(triangle_valid_[i])
                {
                    const auto &tri=mesh_.triangles[i];const auto &v=tri.indices;
                    const float d=triangle_hit(origin,direction,points_[v[0]],points_[v[1]],points_[v[2]]);
                    if(d<nearest){nearest=d;region=tri.region;}
                }
            }
            else
            {
                if(count+2>stack.size())return true;
                stack[count++]=node.left;stack[count++]=node.right;
            }
        }
        return region<0||(region<32&&(own_regions&(1u<<region)));
    }
private:
    Mesh mesh_;Frame last_{};eye_gaze::Matrix object_{};
    std::vector<Vec3> points_;std::vector<std::uint8_t> vertex_valid_,triangle_valid_;std::vector<Box> boxes_;
    bool ready_=false;std::size_t valid_triangles_=0;std::uint64_t refits_=0;
};
}
