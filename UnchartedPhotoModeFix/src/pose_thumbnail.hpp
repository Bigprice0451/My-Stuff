#pragma once
#include "native_body_export_identity.hpp"
#include "photo_thumbnail.hpp"

namespace pose_thumbnail
{
// Content-addressed sidecars keep V1/V2/V3 poses and all existing DAZ readers
// compatible. The key includes the original rig plus every owned channel, but
// excludes names/IDs so a rename retains its preview and an edit cannot reuse
// the previous pose's picture. Old sidecars remain recoverable with backups.
inline std::string filename(const pose_editor::Record &source)
{
    auto record=source;record.name="thumbnail";record.custom=true;
    std::string hash;
    if(!native_body::export_identity({1,std::move(record)},hash))return {};
    return "chloe-pose-"+hash+".png";
}
inline bool save(const std::filesystem::path &path,const photo_thumbnail::Image &image)
{
    std::vector<std::uint8_t> bytes;if(!photo_thumbnail::encode_png(image,bytes))return false;
    camera_bookmarks::detail::Snapshot before,after;
    if(!camera_bookmarks::detail::read(path,before))return false;
    return bool(camera_bookmarks::detail::commit_bytes(path,before,
        std::string(reinterpret_cast<const char *>(bytes.data()),bytes.size()),after));
}
}
