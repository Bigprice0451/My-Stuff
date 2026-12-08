#pragma once
#include "tongue_controls.hpp"
#include "camera_bookmarks.hpp"

namespace tongue
{
namespace file=camera_bookmarks::detail;
struct Preset {std::string name;Angles angles{};float extension_mm=0;};
inline std::string encode(const Preset &preset)
{
    std::string text="GENESIS9_TONGUE_CONTROLS 2\nNAME ";file::quoted(text,preset.name);text+='\n';
    for(unsigned bone=0;bone<5;++bone)
    {
        text+=rig::bones[bone].name;
        for(float value:preset.angles[bone])file::append_float(text,value);
        text+='\n';
    }
    text+="EXTENSION_MM";file::append_float(text,preset.extension_mm);text+='\n';return text;
}
inline bool decode(std::string_view text,Preset &out)
{
    if(text.size()>8192)return false;
    std::string_view row;Preset parsed;
    if(!file::next_line(text,row))return false;
    const bool extended=row=="GENESIS9_TONGUE_CONTROLS 2";
    if((!extended&&row!="GENESIS9_TONGUE_CONTROLS 1")||!file::next_line(text,row))return false;
    file::Line name{row};
    if(name.token()!="NAME"||!name.quoted(parsed.name)||!name.end()||!file::valid_text(parsed.name,160))return false;
    for(unsigned bone=0;bone<5;++bone)
    {
        if(!file::next_line(text,row))return false;
        file::Line line{row};if(line.token()!=rig::bones[bone].name)return false;
        for(float &value:parsed.angles[bone])if(!file::number(line,value))return false;
        if(!line.end())return false;
    }
    tongue::Prepared prepared;
    if(extended)
    {
        if(!file::next_line(text,row))return false;
        file::Line line{row};if(line.token()!="EXTENSION_MM"||!file::number(line,parsed.extension_mm)||!line.end())return false;
    }
    if(!text.empty()||!prepare(parsed.angles,prepared,parsed.extension_mm))return false;
    out=std::move(parsed);return true;
}
// Select Genesis 9 Mouth in DAZ. This exports the original five source bone
// controls, never a fabricated five-bone inverse of Chloe's three native bones.
inline std::string duf(const Preset &preset)
{
    std::string text="{\"file_version\":\"0.6.0.0\",\"asset_info\":{\"id\":\"/PhotoStudio/Tongue.duf\",\"type\":\"preset_pose\",\"contributor\":{\"author\":\"Photo Studio\"}},\"scene\":{\"animations\":[";
    for(unsigned bone=0;bone<5;++bone)for(unsigned axis=0;axis<3;++axis)
    {
        if(bone||axis)text+=',';
        text+="{\"url\":\"name://@selection/"+std::string(rig::bones[bone].name)+":?rotation/"+"xyz"[axis]+"/value\",\"keys\":[[0,";
        file::append_float(text,preset.angles[bone][axis]);text+="]]}";
    }
    text+=",{\"url\":\"name://@selection/tongue01:?translation/z/value\",\"keys\":[[0,";
    file::append_float(text,preset.extension_mm*.1f);text+="]]}";
    text+="]},\"extra\":[{\"type\":\"studio/scene_data\",\"PhotoStudioTongueName\":";
    file::quoted(text,preset.name);text+="}]}\n";return text;
}
// Publish a complete new folder atomically. Existing presets and source DUFs
// are never replaced. Both game-readable source and DAZ preset share one name.
inline camera_bookmarks::Result save(const std::filesystem::path &root,const Preset &preset,std::filesystem::path &published)
{
    using E=camera_bookmarks::Error;
    Prepared prepared;
    if(root.empty()||!file::valid_text(preset.name,160)||!prepare(preset.angles,prepared,preset.extension_mm))
        return file::fail(E::invalid_data,"Invalid tongue preset name or controls");
    std::error_code error;std::filesystem::create_directories(root,error);
    if(error)return file::fail(E::io_error,"Cannot create the tongue preset folder");
    static std::atomic<unsigned> sequence{0};
    FILETIME stamp{};GetSystemTimeAsFileTime(&stamp);
    const auto ticks=(std::uint64_t{stamp.dwHighDateTime}<<32)|stamp.dwLowDateTime;
    const auto stem=L"Tongue-"+std::to_wstring(ticks)+L"-"+std::to_wstring(++sequence);
    const auto staging=root/(stem+L".pending"),destination=root/stem;
    if(!std::filesystem::create_directory(staging,error)||error)
        return file::fail(E::io_error,"Cannot stage a unique tongue preset");
    struct Cleanup
    {
        std::filesystem::path path;bool owned=true;
        ~Cleanup(){if(owned){DeleteFileW((path/L"Controls.tongue").c_str());DeleteFileW((path/L"Tongue.duf").c_str());RemoveDirectoryW(path.c_str());}}
    } cleanup{staging};
    file::Snapshot committed;
    if(auto result=file::commit_bytes(staging/L"Controls.tongue",{},encode(preset),committed);!result)return result;
    if(auto result=file::commit_bytes(staging/L"Tongue.duf",{},duf(preset),committed);!result)return result;
    if(!MoveFileExW(staging.c_str(),destination.c_str(),MOVEFILE_WRITE_THROUGH))
        return file::io("Cannot publish the complete tongue preset");
    cleanup.owned=false;published=destination;
    return {};
}
}
