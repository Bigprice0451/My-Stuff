#include "../src/thumbnail_camera.hpp"
#include "../src/pose_thumbnail.hpp"
#include <cstdio>
#include <cstdlib>

static unsigned checks=0;
static void require(bool ok,const char *why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
using namespace thumbnail_camera;
int main()
{
    Subject subject;subject.valid=true;
    subject.head={{1,0,0,0,0,0,1,1.6,0,-1,0,0}};subject.chest=subject.head;subject.chest.values[7]=1.2;
    camera_bookmarks::Transform original;original.position={3,2,-4};
    for(float roll:{-179.f,-50.f,0.f,65.f,179.f})for(float aspect:{.6f,1.f,16.f/9,32.f/9})
    for(unsigned posture=0;posture<3;++posture)
    {
        const auto q=free_camera::from_axis_angle({0,1,0},.4f);
        original.quaternion={q.x,q.y,q.z,q.w};original.roll_degrees=roll;
        const auto native=free_camera::from_axis_angle({0,0,1},roll*.01745329252f);
        const auto final=free_camera::multiply(q,native);
        const auto right=free_camera::camera_right(final),up=free_camera::rotate(final,{0,1,0}),forward=free_camera::camera_forward(final);
        native_photo_projection::Snapshot projection;
        projection.origin=original.position;projection.right={right.x,right.y,right.z};
        projection.up={up.x,up.y,up.z};projection.forward={forward.x,forward.y,forward.z};
        projection.horizontal_cotangent=1.2;projection.inverse_aspect=1/aspect;
        for(unsigned i=0;i<subject.points.size();++i)
        {
            const float a=float(i%5)/4,b=float((i/5)%7)/6,c=float(i/35)/6;
            subject.points[i]=posture==0?Vec3{a*1.4f-.7f,b*1.8f,c*.3f}:
                posture==1?Vec3{a*1.2f-.6f,b*1.2f,c*1.2f}:Vec3{a*2.1f-1.f,b*.4f,c*.8f};
        }
        for(Kind kind:{Kind::body,Kind::face})
        {
            Frame framed;const auto before=original;
            const unsigned h=1000,w=unsigned(h*aspect);
            require(frame(subject,kind,original,projection,w,h,framed),"standing/seated/lying framing across aspect ratios and roll");
            require(!std::memcmp(&before,&original,sizeof(original)),"original position, angle, zoom and roll untouched");
            const auto &m=framed.manual.quaternion;
            const auto actual=free_camera::multiply(Quaternion{m[0],m[1],m[2],m[3]},native);
            require(free_camera::dot(free_camera::camera_forward(actual),vec(framed.rendered.forward))>.99999f&&
                free_camera::dot(free_camera::rotate(actual,{0,1,0}),vec(framed.rendered.up))>.99999f,
                "actual final roll stage yields the intended upright capture view");
            if(kind==Kind::body)for(auto p:subject.points)
            {
                std::array<float,2> screen;
                require(native_photo_projection::project(framed.rendered,{p.x,p.y,p.z},float(w),float(h),screen)&&
                    screen[0]>framed.crop.x&&screen[0]<framed.crop.x+framed.crop.width&&
                    screen[1]>framed.crop.y&&screen[1]<framed.crop.y+framed.crop.height,
                    "all body joints fit inside the portrait crop");
            }
            Session session;const auto id=session.start(framed,4,9,100);
            require(id&&session.active()&&!session.start(framed,4,9,101),"one capture owns the temporary view");
            require(session.poll(id,framed.rendered,w,h,101)==Status::waiting,"matching projection before native application is not a receipt");
            camera_bookmarks::Transform target=original;
            require(session.override_view(4,9,true,102,target),"native thread applies the copied view");
            require(session.poll(id,projection,w,h,103)==Status::waiting,"old GPU camera cannot be captured");
            require(session.poll(id,framed.rendered,w,h,104)==Status::waiting&&
                session.poll(id,framed.rendered,w,h,105)==Status::ready,"two complete matching render frames required");
            session.cancel(id);target=original;
            require(!session.override_view(4,9,true,106,target)&&!std::memcmp(&target,&original,sizeof(target)),
                "cancellation immediately returns untouched camera output");
            const auto next=session.start(framed,4,9,200);session.cancel(id);
            require(next&&session.active(),"stale cancellation cannot end a later capture");
            target=original;
            require(!session.override_view(4,10,true,201,target)&&!session.active(),"changed body session cancels before render");
            require(session.start(framed,4,9,300)&&!session.override_view(4,9,false,301,target),"playback cancels immediately");
            require(session.start(framed,4,9,400)&&!session.override_view(5,9,true,401,target),"changed camera context cancels");
            const auto timed=session.start(framed,4,9,500);
            require(timed&&session.poll(timed,framed.rendered,w,h,3500)==Status::failed&&!session.active(),"timeout releases capture ownership");
            const auto resized=session.start(framed,4,9,4000);
            require(resized&&session.poll(resized,framed.rendered,w+1,h,4001)==Status::failed,"resize cannot pair a stale crop and image");
        }
    }
    pose_editor::Record record;record.name="First name";record.custom=true;record.source.id="thumbnail-test-rig";
    record.source.joint_sha256.fill(1);
    for(auto &joint:record.owned){joint.values[0]=joint.values[1]=joint.values[2]=joint.values[7]=1;}
    const auto name=pose_thumbnail::filename(record);require(!name.empty(),"pose image key is available");
    record.name="Renamed";require(pose_thumbnail::filename(record)==name,"rename retains image");
    record.owned[0].values[8]+=.01f;require(pose_thumbnail::filename(record)!=name,"joint change cannot borrow old image");
    record.owned[0].values[8]-=.01f;record.supplemental_scale[0]=1.25f;
    require(pose_thumbnail::filename(record)!=name,"breast scale participates in image identity");
    const auto path=std::filesystem::temp_directory_path()/("chloe-thumbnail-test-"+std::to_string(GetCurrentProcessId())+".png");
    require(!std::filesystem::exists(path)&&!std::filesystem::exists(path.string()+".bak"),"owned persistence fixture path");
    photo_thumbnail::Image image{1,1,{10,20,30,255}};
    require(pose_thumbnail::save(path,image),"real PNG saved atomically");
    camera_bookmarks::detail::Snapshot before,after,backup;
    require(bool(camera_bookmarks::detail::read(path,before)),"read first image");
    image.bgra={100,120,130,255};require(pose_thumbnail::save(path,image),"same pose can refresh its lighting thumbnail");
    require(camera_bookmarks::detail::read(path,after)&&camera_bookmarks::detail::read(path.string()+".bak",backup)&&
        before.bytes==backup.bytes&&after.bytes!=before.bytes,"previous image retained in backup");
    require(DeleteFileW(path.c_str())&&DeleteFileW(std::filesystem::path(path.string()+".bak").c_str()),"remove only owned fixture files");
    std::printf("Thumbnail cameras: %u checks passed; framing, native roll composition, restore/cancel/timeouts and real PNG sidecars.\n",checks);
}
