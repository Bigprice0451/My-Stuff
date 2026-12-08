#pragma once
#include "accessory_shape.hpp"
#include "camera_bookmarks.hpp"

namespace accessory
{
struct ShapePreset
{
    std::uint64_t id=0;
    std::string name;
    PaletteShape shape;
    Offset offset;
    bool hidden=false;
};
struct ShapePresetSummary
{
    std::uint64_t id=0;
    std::string name;
    bool hair=true,hidden=false;
    std::size_t rig_count=0;
};

// UI-thread-owned persistent library of COMPLETE visible skin palettes.
// The profile binds original native rig identity, count, anchor convention and
// inverse-bind-inclusive 3x4 float32 layout. There are no process pointers or GPU
// resource identifiers. Saved shapes do not claim to preserve physics momentum.
// Placement files remain separate and are never relabeled as complete shapes.
//
// UTF-8/LF v1 grammar (writer emits exact float32 decimal values):
//   UNCHARTED_ACCESSORY_SHAPES 1
//   PROFILE chloe-complete-anchor-skin-palette-20260907-v1
//   NEXT_ID 2
//   DEFAULTS 1 0
//   SHAPE 1 HAIR 0 "Name" tx ty tz rx ry rz px py pz 2
//   RIG <original hierarchy identity as uint32> <exact joint count>
//   MATRIX <12 float32 values, one complete skin record>
//   ... one MATRIX for EVERY joint, then next RIG if present ...
//   END_SHAPE
// Comments/blank lines are accepted between complete shapes only.
//
// Shared camera storage supplies bounded reads, exclusive file locks, external
// identity/byte-change detection, flushed temporary writes, .bak and atomic
// replacement. Failure retains in-memory data and preserves the old primary.
// Failed load/external modification disables saving until explicit valid reload.
class ShapeStore
{
public:
    using Result=camera_bookmarks::Result;
    using Error=camera_bookmarks::Error;
    static constexpr std::size_t limit=128;
    static constexpr std::size_t byte_limit=camera_bookmarks::file_byte_limit;
    static constexpr std::string_view profile="chloe-complete-anchor-skin-palette-20260907-v1";

    Result load(const std::filesystem::path &path)
    {
        namespace file=camera_bookmarks::detail;
        if(path.empty()){writable_=false;return fail(Error::invalid_data,"Accessory shape path is empty");}
        std::error_code error;
        const auto absolute=std::filesystem::absolute(path,error).lexically_normal();
        if(error){writable_=false;return fail(Error::io_error,"Cannot resolve accessory shape path");}
        file::Snapshot snapshot;
        auto result=file::read(absolute,snapshot);
        std::vector<ShapePreset> presets;
        std::array<std::uint64_t,2> defaults{};
        std::uint64_t next=1;
        if(result&&snapshot.exists)result=decode(snapshot.bytes,presets,defaults,next);
        if(!result){writable_=false;return result;}
        path_=absolute;snapshot_=std::move(snapshot);presets_.swap(presets);
        defaults_=defaults;next_=next;loaded_=writable_=true;
        return {};
    }
    bool can_save()const{return loaded_&&writable_;}
    std::vector<ShapePresetSummary> list(bool hair)const
    {
        // Browsing each frame copies names only, never every complete palette.
        std::vector<ShapePresetSummary> summaries;
        for(const auto &preset:presets_)
            if(preset.shape.hair==hair)summaries.push_back({preset.id,preset.name,hair,preset.hidden,preset.shape.rigs.size()});
        return summaries;
    }
    std::optional<ShapePreset> find(std::uint64_t id)const
    {for(const auto &preset:presets_)if(preset.id==id)return preset;return {};}
    std::uint64_t default_id(bool hair)const{return defaults_[hair?0:1];}
    Result save(std::string name,const PaletteShape &shape,const Offset &offset,bool hidden)
    {
        if(next_==std::numeric_limits<std::uint64_t>::max())return fail(Error::id_exhausted,"Accessory shape IDs are exhausted");
        auto presets=presets_;
        presets.push_back({next_,std::move(name),shape,offset,hidden});
        return commit(std::move(presets),defaults_,next_+1,next_);
    }
    Result rename(std::uint64_t id,std::string name)
    {
        auto presets=presets_;
        for(auto &preset:presets)if(preset.id==id)
        {preset.name=std::move(name);return commit(std::move(presets),defaults_,next_,id);}
        return fail(Error::not_found,"The accessory shape no longer exists");
    }
    Result remove(std::uint64_t id)
    {
        auto presets=presets_;auto defaults=defaults_;
        const auto found=std::find_if(presets.begin(),presets.end(),[&](const auto &preset){return preset.id==id;});
        if(found==presets.end())return fail(Error::not_found,"The accessory shape no longer exists");
        presets.erase(found);
        for(auto &entry:defaults)if(entry==id)entry=0;
        return commit(std::move(presets),defaults,next_,id);
    }
    Result set_default(bool hair,std::uint64_t id)
    {auto defaults=defaults_;defaults[hair?0:1]=id;return commit(presets_,defaults,next_,id);}

private:
    static Result fail(Error error,std::string message){return {error,std::move(message),0};}
    static Result validate(const std::vector<ShapePreset> &presets,
                           const std::array<std::uint64_t,2> &defaults,std::uint64_t next)
    {
        if(!next)return fail(Error::invalid_data,"Invalid next accessory shape ID");
        if(presets.size()>limit)return fail(Error::limit_reached,"The accessory shape limit is 128");
        for(std::size_t index=0;index<presets.size();++index)
        {
            const auto &preset=presets[index];Affine checked;
            if(!preset.id||preset.id>=next||!camera_bookmarks::detail::valid_text(preset.name,160)||
               !valid_palette_shape(preset.shape)||!offset_matrix(preset.offset,checked))
                return fail(Error::invalid_data,"Invalid or incomplete accessory shape, name or placement");
            for(std::size_t previous=0;previous<index;++previous)
            {
                const auto &other=presets[previous];
                if(preset.id==other.id)return fail(Error::invalid_data,"Duplicate accessory shape ID");
                if(preset.shape.hair==other.shape.hair&&camera_bookmarks::same_name(preset.name,other.name))
                    return fail(Error::name_exists,"This accessory already has a shape with that name");
            }
        }
        for(unsigned side=0;side<defaults.size();++side)
            if(defaults[side]&&std::none_of(presets.begin(),presets.end(),[&](const auto &entry)
                {return entry.id==defaults[side]&&entry.shape.hair==(side==0);}))
                return fail(Error::invalid_data,"The default accessory shape does not exist for that accessory");
        return {};
    }
    static std::string encode(const std::vector<ShapePreset> &presets,
                              const std::array<std::uint64_t,2> &defaults,std::uint64_t next)
    {
        namespace file=camera_bookmarks::detail;
        std::string text="UNCHARTED_ACCESSORY_SHAPES 1\nPROFILE "+std::string(profile)+"\nNEXT_ID "+std::to_string(next)+
            "\nDEFAULTS "+std::to_string(defaults[0])+" "+std::to_string(defaults[1])+"\n";
        for(const auto &preset:presets)
        {
            text+="SHAPE "+std::to_string(preset.id)+" "+(preset.shape.hair?"HAIR ":"NECKLACE ")+(preset.hidden?"1 ":"0 ");
            file::quoted(text,preset.name);
            for(const auto &values:{preset.offset.translation,preset.offset.rotation,preset.offset.pivot})
                for(float value:values)file::append_float(text,value);
            text+=" "+std::to_string(preset.shape.rigs.size())+"\n";
            for(const auto &rig:preset.shape.rigs)
            {
                text+="RIG "+std::to_string(rig.identity)+" "+std::to_string(rig.matrices.size())+"\n";
                for(const auto &matrix:rig.matrices)
                {
                    text+="MATRIX";
                    for(float value:matrix)file::append_float(text,value);
                    text+='\n';
                }
            }
            text+="END_SHAPE\n";
        }
        return text;
    }
    static Result decode(std::string_view text,std::vector<ShapePreset> &presets,
                          std::array<std::uint64_t,2> &defaults,std::uint64_t &next)
    {
        namespace file=camera_bookmarks::detail;
        if(text.size()>byte_limit)return fail(Error::limit_reached,"The accessory shape file exceeds 2 MiB");
        if(text.starts_with("\xEF\xBB\xBF"))text.remove_prefix(3);
        std::string_view row;
        if(!file::next_line(text,row)||row!="UNCHARTED_ACCESSORY_SHAPES 1"||
           !file::next_line(text,row)||row!="PROFILE "+std::string(profile))
            return fail(Error::invalid_data,"Unsupported accessory shape format or rig profile");
        if(!file::next_line(text,row))return fail(Error::invalid_data,"Missing next accessory shape ID");
        file::Line ids{row};
        if(ids.token()!="NEXT_ID"||!file::number(ids,next)||!ids.end())return fail(Error::invalid_data,"Invalid next accessory shape ID");
        if(!file::next_line(text,row))return fail(Error::invalid_data,"Missing accessory shape defaults");
        file::Line def{row};
        if(def.token()!="DEFAULTS"||!file::number(def,defaults[0])||!file::number(def,defaults[1])||!def.end())
            return fail(Error::invalid_data,"Invalid accessory shape defaults");
        while(file::next_line(text,row))
        {
            if(row.empty()||row.starts_with('#'))continue;
            if(presets.size()>=limit)return fail(Error::limit_reached,"The accessory shape limit is 128");
            file::Line line{row};ShapePreset preset;unsigned hidden=0,rig_count=0;
            if(line.token()!="SHAPE"||!file::number(line,preset.id))return fail(Error::invalid_data,"Malformed accessory shape");
            const auto kind=line.token();
            if(kind!="HAIR"&&kind!="NECKLACE")return fail(Error::invalid_data,"Unknown accessory shape kind");
            preset.shape.hair=kind=="HAIR";
            if(!file::number(line,hidden)||hidden>1||!line.quoted(preset.name))
                return fail(Error::invalid_data,"Malformed accessory shape name or visibility");
            preset.hidden=hidden!=0;
            for(auto *values:{&preset.offset.translation,&preset.offset.rotation,&preset.offset.pivot})
                for(float &value:*values)if(!file::number(line,value))return fail(Error::invalid_data,"Malformed accessory shape placement");
            if(!file::number(line,rig_count)||!rig_count||rig_count>(preset.shape.hair?2u:1u)||!line.end())
                return fail(Error::invalid_data,"Invalid accessory shape rig count");
            for(unsigned index=0;index<rig_count;++index)
            {
                if(!file::next_line(text,row))return fail(Error::invalid_data,"Accessory shape is missing a rig");
                file::Line rig_line{row};RigPalette rig;unsigned count=0;
                if(rig_line.token()!="RIG"||!file::number(rig_line,rig.identity)||!file::number(rig_line,count)||
                   !count||count!=palette_joint_count(rig.identity)||!rig_line.end())
                    return fail(Error::invalid_data,"Unknown accessory rig or incomplete joint count");
                rig.matrices.resize(count);
                for(auto &matrix:rig.matrices)
                {
                    if(!file::next_line(text,row))return fail(Error::invalid_data,"Accessory shape is missing a skin matrix");
                    file::Line matrix_line{row};
                    if(matrix_line.token()!="MATRIX")return fail(Error::invalid_data,"Malformed accessory skin matrix");
                    for(float &value:matrix)if(!file::number(matrix_line,value))return fail(Error::invalid_data,"Malformed accessory skin matrix value");
                    if(!matrix_line.end()||!valid_skin_matrix(matrix))return fail(Error::invalid_data,"Invalid accessory skin matrix");
                }
                preset.shape.rigs.push_back(std::move(rig));
            }
            if(!file::next_line(text,row)||row!="END_SHAPE")return fail(Error::invalid_data,"Incomplete accessory shape record");
            presets.push_back(std::move(preset));
        }
        return validate(presets,defaults,next);
    }
    Result commit(std::vector<ShapePreset> presets,std::array<std::uint64_t,2> defaults,
                   std::uint64_t next,std::uint64_t id)
    {
        if(!loaded_)return fail(Error::not_loaded,"Load accessory shapes before saving");
        if(!writable_)return fail(Error::read_only,"Reload a valid accessory shape file before saving");
        if(auto result=validate(presets,defaults,next);!result)return result;
        auto bytes=encode(presets,defaults,next);
        if(bytes.size()>byte_limit)return fail(Error::limit_reached,"The accessory shape library has reached its 2 MiB limit");
        camera_bookmarks::detail::Snapshot committed;
        if(auto result=camera_bookmarks::detail::commit_bytes(path_,snapshot_,bytes,committed);!result)
        {if(result.code==Error::external_change)writable_=false;return result;}
        presets_.swap(presets);defaults_=defaults;next_=next;snapshot_=std::move(committed);
        return {Error::none,{},id};
    }
    std::filesystem::path path_;
    camera_bookmarks::detail::Snapshot snapshot_;
    std::vector<ShapePreset> presets_;
    std::array<std::uint64_t,2> defaults_{};
    std::uint64_t next_=1;
    bool loaded_=false,writable_=false;
};
}
