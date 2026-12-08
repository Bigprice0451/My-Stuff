#pragma once
#include "thumbnail_camera.hpp"
#include "native_accessory_lock.hpp"
#include "photo_thumbnail_runtime.hpp"

namespace thumbnail_capture
{
struct Host
{
    thumbnail_camera::Session &camera;
    camera_bookmarks::Session &bookmarks;
    native_photo_projection::Runtime &projection;
    accessory::Runtime &subject;
};
// Render-thread job; only copied camera commands reach the game update thread.
// GPU readback runs after two verified frames, before ReShade draws its UI.
class Job
{
public:
    ~Job(){cancel();}
    void cancel()
    {if(camera_&&id_)camera_->cancel(id_);camera_=nullptr;id_=0;deadline_=0;requested_=false;}
    thumbnail_camera::Status step(Host &host,reshade::api::effect_runtime &display,
        reshade::api::color_space color,std::uint32_t body_epoch,thumbnail_camera::Kind kind,photo_thumbnail::Image &image)
    {
        using thumbnail_camera::Status;
        const auto now=GetTickCount64();
        if(!requested_)
        {host.subject.request_thumbnail_subject();requested_=true;deadline_=now+4000;}
        if(now>=deadline_){cancel();return Status::failed;}
        unsigned width=0,height=0;display.get_screenshot_width_and_height(&width,&height);
        native_photo_projection::Snapshot projection;
        if(!host.projection.read(projection))return Status::waiting;
        if(!id_)
        {
            const auto source=host.subject.thumbnail_subject();const auto view=host.bookmarks.snapshot();
            if(!source.valid||!view.available||!view.has_camera||!view.lens_settled||view.restore_status==1)return Status::waiting;
            if(!thumbnail_camera::frame(source,kind,view.camera,projection,width,height,frame_))
            {cancel();return Status::failed;}
            id_=host.camera.start(frame_,view.epoch,body_epoch,now);
            if(!id_)return Status::waiting;
            camera_=&host.camera;
            char message[384]{};
            std::snprintf(message,sizeof(message),
                "Photo Studio thumbnail %s: camera request %llu, body epoch %u, position %.4f %.4f %.4f, original %.4f %.4f %.4f, crop %u %u %u %u, lens %.4f / %.4f.",
                kind==thumbnail_camera::Kind::face?"face":"body",static_cast<unsigned long long>(id_),body_epoch,
                frame_.manual.position[0],frame_.manual.position[1],frame_.manual.position[2],
                view.camera.position[0],view.camera.position[1],view.camera.position[2],
                frame_.crop.x,frame_.crop.y,frame_.crop.width,frame_.crop.height,view.camera.fov_degrees,view.camera.roll_degrees);
            reshade::log::message(reshade::log::level::info,message);
            return Status::waiting;
        }
        const auto status=host.camera.poll(id_,projection,width,height,now);
        if(status==Status::waiting)return status;
        if(status==Status::failed){cancel();return status;}
        const bool captured=photo_thumbnail::read_screenshot(display,color,image,frame_.crop);
        native_photo_projection::Snapshot after;
        const bool unchanged=host.projection.read(after)&&
            host.camera.poll(id_,after,width,height,GetTickCount64())==Status::ready;
        reshade::log::message(captured&&unchanged?reshade::log::level::info:reshade::log::level::warning,
            captured&&unchanged?"Photo Studio thumbnail: framed image captured; original camera retained.":
                "Photo Studio thumbnail: readback or final camera validation failed; original camera retained.");
        cancel();
        return captured&&unchanged?Status::ready:Status::failed;
    }
private:
    thumbnail_camera::Session *camera_=nullptr;
    thumbnail_camera::Frame frame_{};
    std::uint64_t id_=0,deadline_=0;bool requested_=false;
};
}
