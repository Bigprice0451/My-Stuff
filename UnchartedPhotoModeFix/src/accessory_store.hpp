#pragma once
#include "accessory_pose.hpp"
#include "camera_bookmarks.hpp"
#include <optional>
#include <vector>

namespace accessory
{
// These records intentionally store placement, not an incomplete imitation of
// a simulated shape. The lock's actual GPU shape remains allocation-owned.
struct PlacementPreset
{
    std::uint64_t id=0;
    bool hair=true,hidden=false;
    std::string name;
    Offset offset;
};
class PlacementStore
{
    using Result=camera_bookmarks::Result;
    using Error=camera_bookmarks::Error;
    static constexpr std::size_t limit=128;
    static constexpr std::string_view profile="chloe-native-head-chest-20260907-v1";
    static Result fail(Error error,std::string message){return {error,std::move(message),0};}
    static Result validate(const std::vector<PlacementPreset> &presets,const std::array<std::uint64_t,2> &defaults,std::uint64_t next)
    {
        if(!next||presets.size()>limit)return fail(Error::invalid_data,"Invalid accessory placement library size or ID");
        for(std::size_t index=0;index<presets.size();++index)
        {
            const auto &preset=presets[index];Affine checked;
            if(!preset.id||preset.id>=next||!camera_bookmarks::detail::valid_text(preset.name,160)||!offset_matrix(preset.offset,checked))
                return fail(Error::invalid_data,"Invalid accessory placement record");
            for(std::size_t previous=0;previous<index;++previous)
            {
                const auto &other=presets[previous];
                if(preset.id==other.id)return fail(Error::invalid_data,"Duplicate accessory placement ID");
                if(preset.hair==other.hair&&camera_bookmarks::same_name(preset.name,other.name))
                    return fail(Error::name_exists,"This accessory already has a placement with that name");
            }
        }
        for(unsigned side=0;side<2;++side)
            if(defaults[side]&&std::none_of(presets.begin(),presets.end(),[&](const auto &entry){return entry.id==defaults[side]&&entry.hair==(side==0);}))
                return fail(Error::invalid_data,"The default accessory placement no longer exists");
        return {};
    }
    static std::string encode(const std::vector<PlacementPreset> &presets,const std::array<std::uint64_t,2> &defaults,std::uint64_t next)
    {
        std::string text="UNCHARTED_ACCESSORY_PLACEMENTS 1\nPROFILE "+std::string(profile)+"\nNEXT_ID "+std::to_string(next)+
            "\nDEFAULTS "+std::to_string(defaults[0])+" "+std::to_string(defaults[1])+"\n";
        for(const auto &preset:presets)
        {
            text+="PLACEMENT "+std::to_string(preset.id)+" "+(preset.hair?"HAIR ":"NECKLACE ")+(preset.hidden?"1 ":"0 ");
            camera_bookmarks::detail::quoted(text,preset.name);
            for(const auto &values:{preset.offset.translation,preset.offset.rotation,preset.offset.pivot})
                for(float value:values)camera_bookmarks::detail::append_float(text,value);
            text+='\n';
        }
        return text;
    }
    static Result decode(std::string_view text,std::vector<PlacementPreset> &presets,std::array<std::uint64_t,2> &defaults,std::uint64_t &next)
    {
        namespace file=camera_bookmarks::detail;
        if(text.starts_with("\xEF\xBB\xBF"))text.remove_prefix(3);
        std::string_view row;
        if(!file::next_line(text,row)||row!="UNCHARTED_ACCESSORY_PLACEMENTS 1"||!file::next_line(text,row)||row!="PROFILE "+std::string(profile))
            return fail(Error::invalid_data,"Unsupported accessory placement format or rig profile");
        if(!file::next_line(text,row))return fail(Error::invalid_data,"Missing next accessory placement ID");
        file::Line ids{row};
        if(ids.token()!="NEXT_ID"||!file::number(ids,next)||!ids.end())return fail(Error::invalid_data,"Invalid next accessory placement ID");
        if(!file::next_line(text,row))return fail(Error::invalid_data,"Missing accessory placement defaults");
        file::Line def{row};
        if(def.token()!="DEFAULTS"||!file::number(def,defaults[0])||!file::number(def,defaults[1])||!def.end())
            return fail(Error::invalid_data,"Invalid accessory placement defaults");
        while(file::next_line(text,row))
        {
            if(row.empty()||row.starts_with('#'))continue;
            file::Line line{row};PlacementPreset preset;unsigned hidden=0;
            if(line.token()!="PLACEMENT"||!file::number(line,preset.id))return fail(Error::invalid_data,"Malformed accessory placement");
            const auto kind=line.token();if(kind!="HAIR"&&kind!="NECKLACE")return fail(Error::invalid_data,"Unknown accessory kind");
            preset.hair=kind=="HAIR";
            if(!file::number(line,hidden)||hidden>1||!line.quoted(preset.name))return fail(Error::invalid_data,"Malformed accessory placement name or visibility");
            preset.hidden=hidden!=0;
            for(auto *values:{&preset.offset.translation,&preset.offset.rotation,&preset.offset.pivot})
                for(float &value:*values)if(!file::number(line,value))return fail(Error::invalid_data,"Malformed accessory placement values");
            if(!line.end())return fail(Error::invalid_data,"Extra accessory placement fields");
            presets.push_back(std::move(preset));
            if(presets.size()>limit)return fail(Error::limit_reached,"The accessory placement limit is 128");
        }
        return validate(presets,defaults,next);
    }
public:
    Result load(const std::filesystem::path &path)
    {
        namespace file=camera_bookmarks::detail;
        if(path.empty()){writable_=false;return fail(Error::invalid_data,"Accessory placement path is empty");}
        std::error_code error;const auto absolute=std::filesystem::absolute(path,error).lexically_normal();
        if(error){writable_=false;return fail(Error::io_error,"Cannot resolve accessory placement path");}
        file::Snapshot snapshot;auto result=file::read(absolute,snapshot);
        std::vector<PlacementPreset> presets;std::array<std::uint64_t,2> defaults{};std::uint64_t next=1;
        if(result&&snapshot.exists)result=decode(snapshot.bytes,presets,defaults,next);
        if(!result){writable_=false;return result;}
        path_=absolute;snapshot_=std::move(snapshot);presets_.swap(presets);defaults_=defaults;next_=next;loaded_=writable_=true;return {};
    }
    bool can_save()const{return loaded_&&writable_;}
    std::vector<PlacementPreset> list(bool hair)const
    {std::vector<PlacementPreset> out;for(const auto &preset:presets_)if(preset.hair==hair)out.push_back(preset);return out;}
    std::optional<PlacementPreset> find(std::uint64_t id)const
    {for(const auto &preset:presets_)if(preset.id==id)return preset;return {};}
    std::uint64_t default_id(bool hair)const{return defaults_[hair?0:1];}
    Result save(bool hair,std::string name,const Offset &offset,bool hidden)
    {
        if(next_==std::numeric_limits<std::uint64_t>::max())return fail(Error::id_exhausted,"Accessory placement IDs are exhausted");
        auto presets=presets_;presets.push_back({next_,hair,hidden,std::move(name),offset});
        return commit(std::move(presets),defaults_,next_+1,next_);
    }
    Result rename(std::uint64_t id,std::string name)
    {
        auto presets=presets_;for(auto &preset:presets)if(preset.id==id)
        {preset.name=std::move(name);return commit(std::move(presets),defaults_,next_,id);}
        return fail(Error::not_found,"The accessory placement no longer exists");
    }
    Result remove(std::uint64_t id)
    {
        auto presets=presets_;auto defaults=defaults_;
        const auto found=std::find_if(presets.begin(),presets.end(),[&](const auto &preset){return preset.id==id;});
        if(found==presets.end())return fail(Error::not_found,"The accessory placement no longer exists");
        presets.erase(found);for(auto &entry:defaults)if(entry==id)entry=0;
        return commit(std::move(presets),defaults,next_,id);
    }
    Result set_default(bool hair,std::uint64_t id)
    {auto defaults=defaults_;defaults[hair?0:1]=id;return commit(presets_,defaults,next_,id);}
private:
    Result commit(std::vector<PlacementPreset> presets,std::array<std::uint64_t,2> defaults,std::uint64_t next,std::uint64_t id)
    {
        if(!loaded_)return fail(Error::not_loaded,"Load accessory placements before saving");
        if(!writable_)return fail(Error::read_only,"Reload a valid accessory placement file before saving");
        if(auto result=validate(presets,defaults,next);!result)return result;
        camera_bookmarks::detail::Snapshot committed;
        if(auto result=camera_bookmarks::detail::commit_bytes(path_,snapshot_,encode(presets,defaults,next),committed);!result)
        {if(result.code==Error::external_change)writable_=false;return result;}
        presets_.swap(presets);defaults_=defaults;next_=next;snapshot_=std::move(committed);return {Error::none,{},id};
    }
    std::filesystem::path path_;
    camera_bookmarks::detail::Snapshot snapshot_;
    std::vector<PlacementPreset> presets_;
    std::array<std::uint64_t,2> defaults_{};
    std::uint64_t next_=1;
    bool loaded_=false,writable_=false;
};
}
