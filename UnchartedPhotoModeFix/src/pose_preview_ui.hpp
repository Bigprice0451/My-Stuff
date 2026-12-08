#pragma once
#include "pose_preview.hpp"
#include "pose_preview_color.hpp"
#include "pose_preview_catalog.generated.hpp"
#include "expression_preview_catalog.generated.hpp"
#include <atomic>

namespace pose_preview
{
inline std::atomic<reshade::api::color_space> display_color{reshade::api::color_space::unknown};
inline color::Profile color_profile(reshade::api::effect_runtime *runtime)
{
    color::Profile profile{static_cast<color::Space>(display_color.load(std::memory_order_acquire)),203};
    unsigned override_space=0;
    reshade::get_config_value(runtime,"STYLE","HdrOverlayOverwriteColorSpaceTo",override_space);
    if(override_space>=1&&override_space<=4)profile.space=static_cast<color::Space>(override_space);
    float brightness=203;
    if(reshade::get_config_value(runtime,"STYLE","HdrOverlayBrightness",brightness)&&
       std::isfinite(brightness)&&brightness>0&&brightness<=10000)profile.white_nits=brightness;
    return profile;
}
inline Backend backend(reshade::api::effect_runtime *runtime)
{
    return {runtime,[](void *context,const photo_thumbnail::Image &image,Texture &out)
    {
        using namespace reshade::api;
        auto *runtime=static_cast<effect_runtime *>(context);
        auto *device=runtime->get_device();
        const auto profile=color_profile(runtime);
        std::vector<float> hdr;
        if(profile.space==color::Space::unknown)return false;
        const bool use_hdr=profile.space!=color::Space::srgb;
        if(use_hdr&&!color::prepare(image,profile,hdr))return false;
        resource texture{};resource_view view{};
        const auto stride=use_hdr?16u:4u;
        const subresource_data data{use_hdr?static_cast<void *>(hdr.data()):const_cast<std::uint8_t *>(image.bgra.data()),image.width*stride,image.width*image.height*stride};
        const auto format=use_hdr?format::r32g32b32a32_float:format::b8g8r8a8_unorm;
        if(!device->create_resource(resource_desc(image.width,image.height,1,1,format,1,memory_heap::default_,
            resource_usage::shader_resource|resource_usage::copy_dest),&data,resource_usage::shader_resource,&texture))return false;
        if(!device->create_resource_view(texture,resource_usage::shader_resource,resource_view_desc(format),&view))
        {static_cast<effect_runtime *>(context)->get_command_queue()->wait_idle();device->destroy_resource(texture);return false;}
        out={texture.handle,view.handle};return true;
    },[](void *context){static_cast<reshade::api::effect_runtime *>(context)->get_command_queue()->wait_idle();},
    [](void *context,Texture texture)
    {
        auto *device=static_cast<reshade::api::effect_runtime *>(context)->get_device();
        if(texture.view)device->destroy_resource_view({texture.view});
        if(texture.resource)device->destroy_resource({texture.resource});
    }};
}

class Panel
{
public:
    void invalidate(){invalidated_=true;}
    void set_directory(const std::filesystem::path &path){directory_=path;}
    void set_expression_directory(const std::filesystem::path &path){expression_directory_=path;}
    void hover(reshade::api::effect_runtime *runtime,std::size_t index,const char *label)
    {
        if(index>=catalog::entries.size())return;
        const auto &entry=catalog::entries[index];
        hover_image(runtime,directory_.empty()||!*entry.file?std::filesystem::path{}:directory_/entry.file,
                    label,nullptr,"Reference preview; Chloe's fit may differ.");
    }
    void hover_expression(reshade::api::effect_runtime *runtime,std::size_t index,const char *label)
    {
        if(index>=expressions::entries.size())return;
        const auto &entry=expressions::entries[index];
        hover_image(runtime,expression_directory_.empty()||!*entry.file?std::filesystem::path{}:expression_directory_/entry.file,
                    label,nullptr,"Reference preview; Chloe's expression may differ.");
    }
    // Body/imported/saved expression controls share one bounded GPU cache. Only
    // the hovered widget opens a tooltip, so eviction cannot free an image that
    // another visible tooltip in this frame still uses.
    void hover_image(reshade::api::effect_runtime *runtime,const std::filesystem::path &path,
                     const char *label,const char *original,const char *caption)
    {
        if(!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort|ImGuiHoveredFlags_AllowWhenDisabled))return;
        if(!ImGui::BeginTooltip())return;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+320);
        ImGui::TextUnformatted(label);
        if(original&&*original)ImGui::Text("Original: %s",original);
        const Preview *preview=nullptr;
        if(runtime)
        {
            const auto profile=color_profile(runtime);
            if(invalidated_||profile!=profile_){cache_.clear(runtime);profile_=profile;invalidated_=false;}
        }
        if(!path.empty()&&cache_.bind(backend(runtime)))preview=cache_.get(path);
        if(preview)ImGui::Image(ImTextureID(preview->texture.view),ImVec2(float(preview->width),float(preview->height)));
        else ImGui::TextUnformatted("Preview unavailable.");
        ImGui::TextUnformatted(caption);
        ImGui::PopTextWrapPos();ImGui::EndTooltip();
    }
    void release(reshade::api::effect_runtime *runtime){cache_.clear(runtime);}
private:
    Cache cache_;color::Profile profile_{};bool invalidated_=false;std::filesystem::path directory_,expression_directory_;
};
} // namespace pose_preview
