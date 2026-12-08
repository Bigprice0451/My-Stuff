#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include "hip_volume_rig.generated.hpp"

namespace hip_volume
{
using Vec=std::array<double,3>;
using Matrix=std::array<double,9>;
using Affine=std::array<double,12>;
// Native solved output stores a row-affine matrix and separate fourth-row scale.
using Record=std::array<float,16>;
using Inputs=std::array<Record,rig::bones.size()>;
struct Correction
{
    std::array<Vec,2> translation{};
    std::array<double,2> strength{};
    double guard=1;
};
struct BoneTransform {Matrix rotation{};Affine skin{};};
// Supplied by the native adapter, outside the small animation-job stack.
struct Workspace
{
    std::array<BoneTransform,rig::bones.size()> bones{};
    std::array<Vec,rig::vertices.size()> positions{},displacements{};
};
inline double dot(Vec a,Vec b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline Vec add(Vec a,Vec b){for(unsigned i=0;i<3;++i)a[i]+=b[i];return a;}
inline Vec subtract(Vec a,Vec b){for(unsigned i=0;i<3;++i)a[i]-=b[i];return a;}
inline Vec scale(Vec a,double factor){for(auto &x:a)x*=factor;return a;}
inline Vec cross(Vec a,Vec b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
inline double length(Vec a){return std::sqrt(dot(a,a));}
inline Vec rotate(const Matrix &m,Vec p)
{Vec out{};for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)out[r]+=m[3*r+c]*p[c];return out;}
inline Vec transform(const Affine &m,Vec p)
{Vec out{};for(unsigned r=0;r<3;++r){out[r]=m[4*r+3];for(unsigned c=0;c<3;++c)out[r]+=m[4*r+c]*p[c];}return out;}
inline double smooth(double x){x=std::clamp(x,0.0,1.0);return x*x*(3-2*x);}

inline bool inverse_transpose(const Matrix &m,Matrix &out)
{
    out={m[4]*m[8]-m[5]*m[7],m[5]*m[6]-m[3]*m[8],m[3]*m[7]-m[4]*m[6],
        m[2]*m[7]-m[1]*m[8],m[0]*m[8]-m[2]*m[6],m[1]*m[6]-m[0]*m[7],
        m[1]*m[5]-m[2]*m[4],m[2]*m[3]-m[0]*m[5],m[0]*m[4]-m[1]*m[3]};
    const double determinant=m[0]*out[0]+m[1]*out[1]+m[2]*out[2];
    if(!std::isfinite(determinant)||determinant<.001||determinant>1000)return false;
    for(auto &value:out)value/=determinant;
    return true;
}
inline bool proper_rotation(Matrix &matrix)
{
    // A polar rotation, unlike normalized columns, excludes native scale/shear
    // from the estimate of shortening caused specifically by blended rotations.
    for(unsigned iteration=0;iteration<12;++iteration)
    {
        Matrix inverse{};if(!inverse_transpose(matrix,inverse))return false;
        double change=0;
        for(unsigned i=0;i<9;++i)
        {
            const double next=.5*(matrix[i]+inverse[i]);
            change=std::max(change,std::abs(next-matrix[i]));matrix[i]=next;
        }
        if(change<1e-11)return true;
    }
    return false;
}
inline bool prepare(const Record &record,const rig::Bone &bone,BoneTransform &out)
{
    out={};
    for(float value:record)if(!std::isfinite(value)||std::abs(value)>10000)return false;
    for(unsigned i=12;i<15;++i)if(record[i]<.01f||record[i]>100)return false;
    for(unsigned r=0;r<3;++r)
    {
        out.skin[4*r+3]=record[4*r+3];
        for(unsigned k=0;k<3;++k)
        {
            const double value=double(record[4*r+k])*record[12+k];
            for(unsigned c=0;c<4;++c)out.skin[4*r+c]+=value*bone.inverse_bind[4*k+c];
        }
        for(unsigned c=0;c<3;++c)out.rotation[3*r+c]=out.skin[4*r+c];
    }
    return proper_rotation(out.rotation);
}
inline double shortening(const rig::Vertex &vertex,const Workspace &work,Vec center)
{
    const Vec radial=subtract(vertex.position,center);Vec blended{};
    for(unsigned i=0;i<vertex.count;++i)
    {
        const auto influence=vertex.influences[i];
        blended=add(blended,scale(rotate(work.bones[influence.bone].rotation,radial),influence.weight));
    }
    return std::max(0.0,length(radial)-length(blended));
}

inline bool surface_guard(Workspace &work,Correction &correction)
{
    // Both corrective translations share the pelvis's rear direction. Thus
    // triangle normals are exactly linear in the common amount a:
    // n(a)=n(0)+a*(cross(de1,e2)+cross(e1,de2)); cross(de1,de2)=0.
    // A rational barrier retains at least 80% of the baseline projected area,
    // and limits relative edge displacement. Unlike the failed static cap, it
    // responds to compression in the current native pose, separately per face.
    for(unsigned index=0;index<rig::vertices.size();++index)
    {
        const auto &vertex=rig::vertices[index];Vec position{};
        for(unsigned i=0;i<vertex.count;++i)
        {
            const auto influence=vertex.influences[i];
            position=add(position,scale(transform(work.bones[influence.bone].skin,vertex.position),influence.weight));
        }
        work.positions[index]=position;
        work.displacements[index]=add(scale(correction.translation[0],vertex.rear_weights[0]),
                                      scale(correction.translation[1],vertex.rear_weights[1]));
    }
    double amount=1;
    for(const auto &face:rig::triangles)
    {
        const auto e1=subtract(work.positions[face[1]],work.positions[face[0]]);
        const auto e2=subtract(work.positions[face[2]],work.positions[face[0]]);
        const auto d1=subtract(work.displacements[face[1]],work.displacements[face[0]]);
        const auto d2=subtract(work.displacements[face[2]],work.displacements[face[0]]);
        const auto normal=cross(e1,e2),derivative=add(cross(d1,e2),cross(e1,d2));
        const double area2=dot(normal,normal);
        if(!std::isfinite(area2)||!std::isfinite(dot(normal,derivative)))return false;
        if(area2<=1e-24)
        {
            // A collapsed native triangle has no trustworthy normal. Never
            // invent its outward direction to allow an unbounded correction.
            if(length(d1)+length(d2)>1e-12)amount=0;
            continue;
        }
        const double loss=std::max(0.0,-dot(normal,derivative)/area2);
        const double budget=1-rig::minimum_projected_area_ratio;
        amount=std::min(amount,budget/(budget+loss));
        const std::array<Vec,3> edges{e1,e2,subtract(e2,e1)};
        const std::array<Vec,3> changes{d1,d2,subtract(d2,d1)};
        for(unsigned edge=0;edge<3;++edge)
        {
            const double size=length(edges[edge]),change=length(changes[edge]);
            if(!std::isfinite(size)||!std::isfinite(change))return false;
            if(size<=1e-12){if(change>1e-12)amount=0;continue;}
            const double allowance=rig::maximum_edge_change_ratio;
            amount=std::min(amount,allowance/(allowance+change/size));
        }
    }
    if(!std::isfinite(amount)||amount<0||amount>1)return false;
    for(auto &translation:correction.translation)translation=scale(translation,amount);
    correction.guard=amount;
    return true;
}
inline bool calculate(const Inputs &inputs,Workspace &work,Correction &result)
{
    for(unsigned i=0;i<inputs.size();++i)if(!prepare(inputs[i],rig::bones[i],work.bones[i]))return false;
    Correction candidate{};
    const Vec rear=rotate(work.bones[rig::pelvis_bone].rotation,{0,0,-1});
    for(unsigned side=0;side<2;++side)
    {
        const auto direction=rig::leg_directions[side];
        const double cosine=dot(rotate(work.bones[rig::pelvis_bone].rotation,direction),
            rotate(work.bones[rig::thigh_bones[side]].rotation,direction));
        const double strength=smooth(.5-cosine);
        if(strength==0)continue;
        double numerator=0,denominator=0;
        for(const auto index:rig::samples[side])
        {
            const auto &vertex=rig::vertices[index];const double weight=vertex.rear_weights[side];
            numerator+=shortening(vertex,work,rig::hip_centers[side])*weight;
            denominator+=weight*weight;
        }
        if(!std::isfinite(numerator)||denominator<=0)return false;
        const double distance=std::min(numerator/denominator,rig::maximum_helper_translation);
        candidate.translation[side]=scale(rear,distance*strength);
        candidate.strength[side]=strength;
    }
    if((candidate.strength[0]>0||candidate.strength[1]>0)&&!surface_guard(work,candidate))return false;
    result=candidate;return true;
}
}
