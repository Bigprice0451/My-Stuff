#pragma once

#include "body_pose_data.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace cloth_pose
{
// Row-major 3x4 affine, matching the native object's first three rows.
// SolvedJoint storage is different: XYZ rotation columns require separate scale.
struct Affine { double values[12]{}; };

inline Affine multiply(const Affine &a,const Affine &b)
{
    Affine out;
    for(unsigned r=0;r<3;++r) for(unsigned c=0;c<4;++c)
    {
        out.values[r*4+c]=c==3 ? a.values[r*4+3] : 0;
        for(unsigned k=0;k<3;++k) out.values[r*4+c]+=a.values[r*4+k]*b.values[k*4+c];
    }
    return out;
}

inline bool finite_joint_components(const body_pose::JointParams &input)
{
    // W lanes 3 and 11 are native scratch/padding, not scale or translation.
    // They can contain NaN bit patterns after a real character evaluation.
    // Preserve those bytes, but validate only the ten transform components.
    for(unsigned i=0;i<12;++i)
        if(i!=3&&i!=11&&!std::isfinite(input.values[i]))return false;
    return true;
}

inline bool joint_affine(const body_pose::JointParams &input,Affine &out)
{
    const auto *p=input.values;
    if(!finite_joint_components(input))return false;
    for(unsigned i=0;i<12;++i)
        if(i!=3&&i!=11&&std::abs(p[i])>=100000)return false;
    for(unsigned i=0;i<3;++i) if(p[i]<0.01f || p[i]>100) return false;
    double x=p[4],y=p[5],z=p[6],w=p[7];
    const double length=std::sqrt(x*x+y*y+z*z+w*w);
    if(length<0.5 || length>2) return false;
    x/=length;y/=length;z/=length;w/=length;
    out={{(1-2*(y*y+z*z))*p[0],2*(x*y-w*z)*p[1],2*(x*z+w*y)*p[2],p[8],
          2*(x*y+w*z)*p[0],(1-2*(x*x+z*z))*p[1],2*(y*z-w*x)*p[2],p[9],
          2*(x*z-w*y)*p[0],2*(y*z+w*x)*p[1],(1-2*(x*x+y*y))*p[2],p[10]}};
    return true;
}

inline bool solved_affine(const float (&source)[16], Affine &result)
{
    for (float value : source)
        if (!std::isfinite(value) || std::abs(value) >= 100000) return false;
    for (unsigned row=0; row<3; ++row)
        for (unsigned column=0; column<4; ++column)
            result.values[row*4+column] = source[row*4+column] * (column<3 ? source[12+column] : 1.0);
    return true;
}

inline bool relative_affine(const Affine &root, const Affine &world, Affine &result)
{
    const auto *m=root.values;
    const double a=m[0], b=m[1], c=m[2], d=m[4], e=m[5], f=m[6], g=m[8], h=m[9], i=m[10];
    const double determinant=a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g);
    if (!std::isfinite(determinant) || determinant<1e-6 || determinant>1e6) return false;
    const std::array<double,9> inverse{(e*i-f*h)/determinant,(c*h-b*i)/determinant,(b*f-c*e)/determinant,
        (f*g-d*i)/determinant,(a*i-c*g)/determinant,(c*d-a*f)/determinant,
        (d*h-e*g)/determinant,(b*g-a*h)/determinant,(a*e-b*d)/determinant};
    for (unsigned row=0; row<3; ++row)
        for (unsigned column=0; column<4; ++column)
        {
            double value=0;
            for (unsigned k=0; k<3; ++k)
                value+=inverse[row*3+k]*(world.values[k*4+column]-(column==3 ? root.values[k*4+3] : 0));
            if (!std::isfinite(value) || std::abs(value)>=100000) return false;
            result.values[row*4+column]=value;
        }
    return true;
}

inline bool affine_joint(const Affine &source, body_pose::JointParams &result)
{
    double r[3][3]{};
    double scale[3]{};
    for (unsigned column=0; column<3; ++column)
    {
        for (unsigned row=0; row<3; ++row) scale[column]+=source.values[row*4+column]*source.values[row*4+column];
        scale[column]=std::sqrt(scale[column]);
        if (!std::isfinite(scale[column]) || scale[column]<0.01 || scale[column]>100) return false;
        for (unsigned row=0; row<3; ++row) r[row][column]=source.values[row*4+column]/scale[column];
    }
    // A native JointParams cannot represent shear or a reflection. Reject those
    // transforms instead of silently fitting a different attachment shape.
    for (unsigned a=0; a<3; ++a)
        for (unsigned b=a+1; b<3; ++b)
            if (std::abs(r[0][a]*r[0][b]+r[1][a]*r[1][b]+r[2][a]*r[2][b])>0.003) return false;
    const double det=r[0][0]*(r[1][1]*r[2][2]-r[1][2]*r[2][1])-r[0][1]*(r[1][0]*r[2][2]-r[1][2]*r[2][0])+r[0][2]*(r[1][0]*r[2][1]-r[1][1]*r[2][0]);
    if (det<0.99 || det>1.01) return false;
    double q[4]{};
    const double trace=r[0][0]+r[1][1]+r[2][2];
    if (trace>0)
    {
        const double s=2*std::sqrt(trace+1);
        q[3]=s/4; q[0]=(r[2][1]-r[1][2])/s; q[1]=(r[0][2]-r[2][0])/s; q[2]=(r[1][0]-r[0][1])/s;
    }
    else
    {
        unsigned a=0;
        if (r[1][1]>r[a][a]) a=1;
        if (r[2][2]>r[a][a]) a=2;
        const unsigned b=(a+1)%3, c=(a+2)%3;
        const double s=2*std::sqrt(1+r[a][a]-r[b][b]-r[c][c]);
        q[a]=s/4; q[b]=(r[a][b]+r[b][a])/s; q[c]=(r[a][c]+r[c][a])/s; q[3]=(r[c][b]-r[b][c])/s;
    }
    double length=0;
    for (double v:q) length+=v*v;
    if (!std::isfinite(length) || length<0.5 || length>1.5) return false;
    length=std::sqrt(length);
    auto next=result; // Native padding values are not ours to alter.
    for (unsigned i=0;i<3;++i)
    {
        if (!std::isfinite(source.values[i*4+3]) || std::abs(source.values[i*4+3])>=100000) return false;
        next.values[i]=static_cast<float>(scale[i]);
        next.values[8+i]=static_cast<float>(source.values[i*4+3]);
    }
    for (unsigned i=0;i<4;++i) next.values[4+i]=static_cast<float>(q[i]/length);
    result=next;
    return true;
}
}
