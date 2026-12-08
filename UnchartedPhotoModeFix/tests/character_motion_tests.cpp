#include "../src/character_motion.hpp"
#include <cstdio>
#include <limits>

int main()
{
    chloe::CharacterMotion motion;
    chloe::BodyMotion reference;
    // A quarter-turn about the up axis. World X acceleration must be returned
    // along the model's local Z axis.
    std::array<float,16> root{0,0,-1,0, 0,1,0,0, 1,0,0,0, 0,0,0,1};
    const chloe::Regions base{{{.08,1.29,.07},{-.08,1.29,.07},{.08,.94,0},{-.08,.94,0}}};
    bool moved=false;
    for (unsigned frame=1; frame<=90; ++frame)
    {
        root[12]=static_cast<float>(.15*std::sin(frame*.1));
        chloe::Regions anchors{}, result=base, repeat=base;
        for (size_t i=0;i<4;++i) anchors[i]={base[i].z+root[12],base[i].y,-base[i].x};
        const auto offset=reference.advance(true,anchors,frame==1 ? 1./60 : frame/60.-(frame-1)/60.);
        if (!motion.apply(1,8,frame,frame/60.,root,result) ||
            !motion.apply(1,8,frame,frame/60.,root,repeat)) return 1;
        for (size_t i=0;i<4;++i)
        {
            const auto d=result[i]-base[i];
            const chloe::Vec3 expected{-offset[i].z,offset[i].y,offset[i].x};
            if ((i<2 && (d-expected).length()>1e-8) || (result[i]-repeat[i]).length()>1e-10) return 2;
            moved |= d.length()>.005;
        }
        for (int percent : {-10,0,1,50,100,150,200,250})
        {
            auto scaled=base;
            if (!motion.apply(1,8,frame,frame/60.,root,scaled,percent)) return 6;
            const auto multiplier=.01*std::clamp(percent,0,200);
            for (size_t i=0;i<4;++i)
                if (((scaled[i]-base[i])-(result[i]-base[i])*multiplier).length()>1e-9) return 7;
        }
    }
    auto result=base;
    if (!moved || !motion.apply(1,9,91,91./60,root,result)) return 3;
    for (size_t i=0;i<4;++i) if ((result[i]-base[i]).length()!=0) return 4;
    // Keep the body fixed and replay the same two timed recoil animations
    // at common frame rates. Compare against the settling motion at rest.
    for (unsigned fps : {30,60,120}) {
        chloe::CharacterMotion firing, holding;
        std::array<double,2> peaks{};
        for (unsigned f=1; f<=2*fps; ++f) {
            const double now=static_cast<double>(f)/fps;
            const auto kick=[now](double start) {
                const double phase=(now-start)/.1;
                return phase>0 && phase<1 ? std::sin(phase*3.141592653589793) : 0.;
            };
            const double recoil=kick(.5)+kick(.7);
            const chloe::Vec3 quiet{0,.04,.35}, grip{0,.04+.012*recoil,.35-.035*recoil};
            chloe::Regions shot=base, still=base, disabled=base, repeated=base;
            if (!firing.apply(1,1,f,now,root,shot,100,&grip) ||
                !holding.apply(1,1,f,now,root,still,100,&quiet) ||
                !firing.apply(1,1,f,now,root,repeated,100,&grip) ||
                !firing.apply(1,1,f,now,root,disabled,0,&grip)) return 8;
            for (size_t i=0;i<4;++i) {
                if ((repeated[i]-shot[i]).length()>1e-9 || (disabled[i]-base[i]).length()>1e-9) return 9;
                const double difference=(shot[i]-still[i]).length();
                if (i<2 && difference>1e-9) return 10;
                if (i>=2) {
                    peaks[i-2]=std::max(peaks[i-2],difference);
                    if ((shot[i]-base[i]).length()>.02101 || (f==2*fps && difference>.0001)) return 11;
                }
            }
        }
        if (std::min(peaks[0],peaks[1])<.0001) return 12;
        std::printf("Stationary recoil at %u fps: peak glute displacement %.2f / %.2f mm\n",
                    fps,peaks[0]*1000.,peaks[1]*1000.);
    }
    // Track two skinned points on each side of the neutral rig. A shared
    // translation would give them simultaneous rearward peaks and fail.
    for (unsigned fps : {30,60,120}) {
        chloe::CharacterMotion shot;
        std::array<double,2> peaks{},peak_times{};
        double first_lift=0,return_lift=0;
        for (unsigned f=1;f<=fps;++f) {
            const double now=static_cast<double>(f)/fps;
            const double phase=(now-.2)/.1;
            const double kick=phase>0 && phase<1 ? std::sin(phase*3.141592653589793) : 0.;
            chloe::Vec3 grip{0,.04+.012*kick,.35-.035*kick};
            auto points=base;
            if (!shot.apply(1,1,f,now,root,points,100,&grip)) return 13;
            auto pose=shot.ripple_pose(100);
            float joint[16]={1,0,0,0,0,1,0,0,0,0,1,0,1,1,1,1};
            const bool active=chloe::apply_ripple_frame(joint,{.16,0,0},{0,.4,0},pose);
            if (now>.85 && active) return 14;
            const auto muted=shot.ripple_pose(0);
            if (muted.lift || muted.lower.length() || muted.upper.length()) return 15;
            // 15 percent is a representative retail rear-helper influence.
            for (unsigned i=0;i<2;++i) {
                const double y=-.03+(i==0 ? .07 : -.07), z=-.084;
                const double back=.15*(z-(joint[9]*y+joint[10]*z+joint[11]));
                if (back>peaks[i]) { peaks[i]=back; peak_times[i]=now; }
            }
            if (now<.35) first_lift=std::max(first_lift,pose.lift);
            else return_lift=std::min(return_lift,pose.lift);
        }
        if (first_lift<.003 || return_lift>-.001 || peaks[0]<.001 || peaks[1]<.001 ||
            peak_times[1]-peak_times[0]<.03) return 16;
        std::printf("Recoil ripple at %u fps: upper %.2f mm, lower %.2f mm, lag %.0f ms\n",
                    fps,1000*peaks[0],1000*peaks[1],1000*(peak_times[1]-peak_times[0]));
    }
    // Exercise the actual skinned-point displacement when Chloe fires left,
    // right or straight ahead, with her body upright or rolled onto its side.
    for (const double yaw : {-.9,0.,.9}) for (const double roll : {0.,.7,1.57}) {
        const chloe::Vec3 side{std::cos(roll),std::sin(roll),0};
        const chloe::Vec3 up{-std::sin(roll),std::cos(roll),0}, back{0,0,-1};
        const auto direction=side*std::sin(yaw)+back*std::cos(yaw);
        const auto before=direction*(-.35)+up*.04;
        const auto after=before+direction*.025+up*.008;
        chloe::RecoilRipples pulse;
        pulse.sample(before,after,1./60,1.,chloe::HipFrame::from(side*.16,up*.4));
        double early=0,late=0;
        unsigned upper_peak=0,lower_peak=0;
        for (unsigned tick=1;tick<43;++tick) {
            float joint[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
            const auto pose=pulse.pose(1+tick*.01,100);
            chloe::apply_ripple_frame(joint,side*.16,up*.4,pose);
            for (unsigned i=0;i<2;++i) {
                const auto v=up*(i==0 ? .04 : -.10)+back*.084;
                const chloe::Vec3 change{
                    joint[0]*v.x+joint[1]*v.y+joint[2]*v.z+joint[3]-v.x,
                    joint[4]*v.x+joint[5]*v.y+joint[6]*v.z+joint[7]-v.y,
                    joint[8]*v.x+joint[9]*v.y+joint[10]*v.z+joint[11]-v.z};
                if (std::abs(change.dot(chloe::cross(up,direction)))>1e-6) return 17;
                const double along=change.dot(direction);
                if (i==0 && along>early) {early=along; upper_peak=tick;}
                if (i==1 && along>late) {late=along; lower_peak=tick;}
            }
        }
        if (early<.01 || late<.01 || lower_peak<upper_peak+3) return 18;
    }
    std::puts("Left, forward and right recoil with upright and rolled hips passed.");
    // Locomotion at the maximum slider setting. Alternate thigh lifts
    // and run the pelvis forward while the firearm aiming signal is absent.
    for(unsigned fps : {30,60,120}) {
        chloe::CharacterMotion running;
        auto walk_root=root;
        chloe::Vec3 previous{};
        double travel=0,step=0;
        for(unsigned f=1;f<=3*fps;++f) {
            const double t=double(f)/fps, stride=std::sin(2*3.14159265*2.8*t);
            walk_root[12]=float(t*3.2);
            auto fresh=base;
            fresh[2].y+=.044*stride;
            fresh[3].y-=.044*stride;
            for(auto &p:fresh) p.y+=.018*std::cos(t*35.18);
            auto solved=fresh;
            if(!running.apply(1,1,f,t,walk_root,solved,200,nullptr)) return 19;
            const auto off=solved[2]-fresh[2];
            travel=std::max(travel,off.length());
            step=std::max(step,(off-previous).length());
            previous=off;
            const auto pulse=running.ripple_pose(200);
            if(pulse.inward || pulse.lift || pulse.upper.length() || pulse.lower.length()) return 20;
        }
        if(travel>.01601 || step*fps>.235) return 21;
        std::printf("Running at %u fps / 200%%: %.2f mm max offset, %.2f mm max frame step, no shot pulse.\n",
                    fps,travel*1000,step*1000);
    }
    // Measure the actual gap of opposite weighted skin points. Both sides
    // must converge on the first kick and separate on the settling stroke.
    {
        chloe::RecoilRipples shot;
        shot.sample({0,0,.35},{0,.01,.322},1./60.,1.,chloe::HipFrame::from({.16,0,0},{0,.4,0}));
        double convergence=0,rebound=0,vertical=0;
        for(unsigned tick=1;tick<43;++tick) {
            const auto pose=shot.pose(1+.01*tick,100);
            std::array<double,2> dx{};
            for(unsigned side=0;side<2;++side) {
                float j[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
                chloe::apply_ripple_frame(j,{.16,0,0},{0,.4,0},pose,side==0 ? -1.:1.);
                dx[side]=.15*(j[1]*(-.03)+j[2]*(-.084)+j[3]);
            }
            convergence=std::max(convergence,dx[1]-dx[0]);
            rebound=std::max(rebound,dx[0]-dx[1]);
            vertical=std::max(vertical,std::abs(.15*pose.lift));
        }
        if(convergence<.006 || rebound<.001 || vertical>convergence*.5) return 22;
        std::printf("Shot: %.2f mm inward gap change and %.2f mm rebound.\n",1000*convergence,1000*rebound);
    }
    root[0]=std::numeric_limits<float>::quiet_NaN();
    if (motion.apply(1,9,92,92./60,root,result)) return 5;
    std::puts("Four regions, rotated and translated root, duplicate evaluations, owner generation and invalid transform passed.");
}
