#pragma once

#include "pose_editor.hpp"
#include "camera_bookmarks.hpp"
#include <vector>

namespace pose_editor
{
// Render/UI-thread storage only. The native Photo/animation threads never
// touch files or Store containers. Pass copied Records through the host's
// epoch-checked selection/edit queue. No library or source DUF is overwritten.
//
// UTF-8 v1 format (float max_digits10, lossless float32):
// UNCHARTED_USER_POSES 1
// NEXT_ID 3
// POSE 1 "stable-source-id" <64 hex SHA256> 0 "Original pose label"
// JOINT <native input index> <12 scale/quaternion/translation floats>
// ... exactly70 JOINT rows in rig::owned_inputs order ...
// END_POSE
// Version 2 preserves those rows and optionally adds, in input order:
// ROTATION 49 <native quaternion XYZW>
// ROTATION 50 <native quaternion XYZW>
// Version 3 can also append SCALE 49/50 <uniform factor>, after all rotations.
// Scale 1 is 100%. Only explicitly changed sides are stored; no source records
// or limb scales change. Older readers safely reject V3, preserving its file.
// Only manually edited breast rotations are owned. Missing rows retain native
// motion. The original 430-joint source hash also seals these bones' bind data.
// Files with no supplemental edits continue to encode as version 1.
// The custom flag is0 for an override of an existing source,1 for a new named
// user pose. Source ID plus exact base-joint hash must match at runtime import.
// Old incompatible records stay recoverable when a product library changes.
//
// File safety is shared with camera_bookmarks::detail::commit_bytes, the one
// authoritative lock/read/evidence/backup/atomic-replace implementation. A
// .bak preserves the previous successful file. A corrupt/external change
// disables saving until explicit reload; no automatic recovery replaces it.
// The same documented noncooperating-rename limitation as camera storage
// applies. Missing file is empty; load never creates a directory or file.
using StoreError=camera_bookmarks::Error;
using StoreResult=camera_bookmarks::Result;
struct StoredPose { std::uint64_t id=0;Record record; };
inline constexpr std::size_t saved_pose_limit=128;

namespace storage_detail
{
namespace file=camera_bookmarks::detail;
inline StoreResult fail(StoreError error,std::string message){return {error,std::move(message),0};}
inline bool valid_record(const Record &record)
{
    if(!file::valid_text(record.name,160)||!file::valid_text(record.source.id,160)||
        std::all_of(record.source.joint_sha256.begin(),record.source.joint_sha256.end(),[](auto byte){return byte==0;}))return false;
    for(const auto &joint:record.owned)
    {
        for(float value:joint.values)if(!std::isfinite(value)||std::abs(value)>100000)return false;
        if(joint.values[0]<=0||joint.values[1]<=0||joint.values[2]<=0||!valid_quaternion(rotation(joint)))return false;
    }
    for(const auto &value:record.supplemental)if(value&&!valid_quaternion(*value))return false;
    for(const auto &value:record.supplemental_scale)if(value&&!valid_scale(*value))return false;
    return true;
}
inline StoreResult validate(const std::vector<StoredPose> &poses,std::uint64_t next)
{
    if(!next)return fail(StoreError::invalid_data,"Next saved-pose ID must be nonzero");
    if(poses.size()>saved_pose_limit)return fail(StoreError::limit_reached,"The saved-pose limit is 128");
    for(std::size_t i=0;i<poses.size();++i)
    {
        const auto &pose=poses[i];
        if(!pose.id||pose.id>=next||!valid_record(pose.record))return fail(StoreError::invalid_data,"Invalid saved-pose record");
        for(std::size_t j=0;j<i;++j)
        {
            const auto &other=poses[j];
            if(pose.id==other.id)return fail(StoreError::invalid_data,"Duplicate saved-pose ID");
            if(!pose.record.custom&&!other.record.custom&&pose.record.source==other.record.source)
                return fail(StoreError::invalid_data,"Duplicate override for the same original pose");
            if(pose.record.custom&&other.record.custom&&camera_bookmarks::same_name(pose.record.name,other.record.name))
                return fail(StoreError::name_exists,"A custom pose already uses that name");
        }
    }
    return {};
}
inline std::string digest_text(const std::array<std::uint8_t,32> &digest)
{
    constexpr char hex[]="0123456789abcdef";std::string value;value.reserve(64);
    for(auto byte:digest){value.push_back(hex[byte>>4]);value.push_back(hex[byte&15]);}return value;
}
inline bool digest_bytes(std::string_view text,std::array<std::uint8_t,32> &digest)
{
    if(text.size()!=64)return false;
    auto nibble=[](char c)->int {return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;};
    for(std::size_t i=0;i<32;++i)
    {const auto a=nibble(text[2*i]),b=nibble(text[2*i+1]);if(a<0||b<0)return false;digest[i]=static_cast<std::uint8_t>((a<<4)|b);}
    return true;
}
inline StoreResult decode(std::string_view text,std::vector<StoredPose> &poses,std::uint64_t &next)
{
    if(text.starts_with("\xEF\xBB\xBF"))text.remove_prefix(3);
    std::string_view row;
    if(!file::next_line(text,row)||(row!="UNCHARTED_USER_POSES 1"&&row!="UNCHARTED_USER_POSES 2"&&row!="UNCHARTED_USER_POSES 3"))return fail(StoreError::invalid_data,"Unsupported saved-pose file header");
    const bool scales=row=="UNCHARTED_USER_POSES 3",extensions=row!="UNCHARTED_USER_POSES 1";
    if(!file::next_line(text,row))return fail(StoreError::invalid_data,"Missing next saved-pose ID");
    file::Line header{row};std::uint64_t parsed_next=0;
    if(header.token()!="NEXT_ID"||!file::number(header,parsed_next)||!header.end())return fail(StoreError::invalid_data,"Invalid next saved-pose ID");
    std::vector<StoredPose> parsed;
    while(file::next_line(text,row))
    {
        file::Line line{row};line.space();if(line.remaining.empty()||line.remaining.front()=='#')continue;
        StoredPose pose;unsigned custom=0;
        if(line.token()!="POSE"||!file::number(line,pose.id)||!line.quoted(pose.record.source.id)||
            !digest_bytes(line.token(),pose.record.source.joint_sha256)||!file::number(line,custom)||custom>1||
            !line.quoted(pose.record.name)||!line.end())return fail(StoreError::invalid_data,"Malformed saved-pose header");
        pose.record.custom=custom!=0;
        for(std::size_t i=0;i<rig::owned_inputs.size();++i)
        {
            if(!file::next_line(text,row))return fail(StoreError::invalid_data,"Incomplete saved-pose joint array");
            file::Line joint{row};unsigned input=0;
            if(joint.token()!="JOINT"||!file::number(joint,input)||input!=rig::owned_inputs[i])
                return fail(StoreError::invalid_data,"Saved-pose native input order changed");
            for(float &value:pose.record.owned[i].values)if(!file::number(joint,value))return fail(StoreError::invalid_data,"Malformed saved-pose joint value");
            if(!joint.end())return fail(StoreError::invalid_data,"Extra saved-pose joint fields");
        }
        if(!file::next_line(text,row))return fail(StoreError::invalid_data,"Missing saved-pose terminator");
        unsigned previous=0;bool reading_scales=false;
        while(extensions&&row!="END_POSE")
        {
            file::Line extra{row};unsigned input=0;Quat quaternion{};
            const auto kind=extra.token();
            if(kind=="SCALE"&&scales&&!reading_scales){reading_scales=true;previous=0;}
            if(!file::number(extra,input)||input<=previous)
                return fail(StoreError::invalid_data,"Malformed or duplicate supplemental input");
            const auto found=std::find(rig::supplemental_inputs.begin(),rig::supplemental_inputs.end(),input);
            if(found==rig::supplemental_inputs.end())return fail(StoreError::invalid_data,"Unsupported supplemental input");
            const auto side=found-rig::supplemental_inputs.begin();
            if(kind=="ROTATION"&&!reading_scales)
            {
                if(!file::number(extra,quaternion.x)||!file::number(extra,quaternion.y)||
                    !file::number(extra,quaternion.z)||!file::number(extra,quaternion.w)||!extra.end()||!valid_quaternion(quaternion))
                    return fail(StoreError::invalid_data,"Malformed supplemental rotation");
                pose.record.supplemental[side]=quaternion;
            }
            else if(kind=="SCALE"&&scales)
            {
                float value=0;
                if(!file::number(extra,value)||!extra.end()||!valid_scale(value))return fail(StoreError::invalid_data,"Malformed supplemental scale");
                pose.record.supplemental_scale[side]=value;
            }
            else return fail(StoreError::invalid_data,"Unsupported supplemental field or order");
            previous=input;
            if(!file::next_line(text,row))return fail(StoreError::invalid_data,"Missing saved-pose terminator");
        }
        if(row!="END_POSE")return fail(StoreError::invalid_data,"Missing saved-pose terminator");
        parsed.push_back(std::move(pose));
        if(parsed.size()>saved_pose_limit)return fail(StoreError::limit_reached,"Too many saved poses");
    }
    if(auto result=validate(parsed,parsed_next);!result)return result;
    poses.swap(parsed);next=parsed_next;return {};
}
inline std::string encode(const std::vector<StoredPose> &poses,std::uint64_t next)
{
    const bool extensions=std::any_of(poses.begin(),poses.end(),[](const auto &pose){
        return std::any_of(pose.record.supplemental.begin(),pose.record.supplemental.end(),[](const auto &value){return value.has_value();});});
    const bool scales=std::any_of(poses.begin(),poses.end(),[](const auto &pose){
        return std::any_of(pose.record.supplemental_scale.begin(),pose.record.supplemental_scale.end(),[](const auto &value){return value.has_value();});});
    std::string text=std::string("UNCHARTED_USER_POSES ")+(scales?"3":extensions?"2":"1")+"\nNEXT_ID "+std::to_string(next)+"\n";
    for(const auto &pose:poses)
    {
        text+="POSE "+std::to_string(pose.id)+" ";file::quoted(text,pose.record.source.id);
        text+=" "+digest_text(pose.record.source.joint_sha256)+" "+(pose.record.custom?"1 ":"0 ");file::quoted(text,pose.record.name);text+='\n';
        for(std::size_t i=0;i<rig::owned_inputs.size();++i)
        {
            text+="JOINT "+std::to_string(rig::owned_inputs[i]);
            for(float value:pose.record.owned[i].values)file::append_float(text,value);
            text+='\n';
        }
        for(unsigned i=0;i<rig::supplemental_inputs.size();++i)if(pose.record.supplemental[i])
        {
            text+="ROTATION "+std::to_string(rig::supplemental_inputs[i]);
            const auto &q=*pose.record.supplemental[i];
            for(float value:{q.x,q.y,q.z,q.w})file::append_float(text,value);
            text+='\n';
        }
        for(unsigned i=0;i<rig::supplemental_inputs.size();++i)if(pose.record.supplemental_scale[i])
        {
            text+="SCALE "+std::to_string(rig::supplemental_inputs[i]);
            file::append_float(text,*pose.record.supplemental_scale[i]);text+='\n';
        }
        text+="END_POSE\n";
    }
    return text;
}
}

class Store
{
    template<class T> static auto find_id(T &poses,std::uint64_t id)
    {return std::find_if(poses.begin(),poses.end(),[&](const auto &pose){return pose.id==id;});}
public:
    StoreResult load(const std::filesystem::path &path)
    {
        if(path.empty()){writable_=false;return storage_detail::fail(StoreError::invalid_data,"Saved-pose path is empty");}
        std::error_code error;const auto absolute=std::filesystem::absolute(path,error).lexically_normal();
        if(error){writable_=false;return storage_detail::fail(StoreError::io_error,"Cannot resolve saved-pose path");}
        storage_detail::file::Snapshot snapshot;auto result=storage_detail::file::read(absolute,snapshot);
        std::vector<StoredPose> poses;std::uint64_t next=1;
        if(result&&snapshot.exists)result=storage_detail::decode(snapshot.bytes,poses,next);
        if(!result){writable_=false;return result;}
        path_=absolute;snapshot_=std::move(snapshot);poses_.swap(poses);next_=next;loaded_=writable_=true;return {};
    }
    bool can_save() const {return loaded_&&writable_;}
    std::filesystem::path path() const {return path_;}
    std::size_t size() const {return poses_.size();}
    std::vector<StoredPose> list() const {return poses_;}
    std::optional<StoredPose> find(std::uint64_t id) const
    {const auto found=find_id(poses_,id);return found==poses_.end()?std::nullopt:std::optional<StoredPose>(*found);}
    std::optional<StoredPose> override_for(const SourceKey &source) const
    {
        const auto found=std::find_if(poses_.begin(),poses_.end(),[&](const auto &pose){return !pose.record.custom&&pose.record.source==source;});
        return found==poses_.end()?std::nullopt:std::optional<StoredPose>(*found);
    }
    StoreResult save_override(Record record)
    {
        record.custom=false;
        if(const auto previous=override_for(record.source))return update(previous->id,std::move(record));
        return add(std::move(record));
    }
    StoreResult save_custom(Record record) {record.custom=true;return add(std::move(record));}
    StoreResult update(std::uint64_t id,Record record)
    {
        auto poses=poses_;const auto found=find_id(poses,id);
        if(found==poses.end())return storage_detail::fail(StoreError::not_found,"Saved pose no longer exists");
        if(found->record.source!=record.source||found->record.custom!=record.custom)
            return storage_detail::fail(StoreError::invalid_data,"Updating a saved pose cannot change its original source");
        found->record=std::move(record);return commit(std::move(poses),next_,id);
    }
    StoreResult rename(std::uint64_t id,std::string name)
    {
        const auto found=find(id);
        if(!found)return storage_detail::fail(StoreError::not_found,"Saved pose no longer exists");
        if(!found->record.custom)return storage_detail::fail(StoreError::invalid_data,"Original pose labels remain part of the product library");
        auto record=found->record;record.name=std::move(name);return update(id,std::move(record));
    }
    StoreResult remove(std::uint64_t id)
    {
        auto poses=poses_;const auto found=find_id(poses,id);
        if(found==poses.end())return storage_detail::fail(StoreError::not_found,"Saved pose no longer exists");
        poses.erase(found);return commit(std::move(poses),next_,id);
    }
private:
    StoreResult add(Record record)
    {
        if(next_==std::numeric_limits<std::uint64_t>::max())return storage_detail::fail(StoreError::id_exhausted,"Saved-pose IDs are exhausted");
        auto poses=poses_;poses.push_back({next_,std::move(record)});return commit(std::move(poses),next_+1,next_);
    }
    StoreResult commit(std::vector<StoredPose> poses,std::uint64_t next,std::uint64_t id)
    {
        if(!loaded_)return storage_detail::fail(StoreError::not_loaded,"Load saved poses before saving");
        if(!writable_)return storage_detail::fail(StoreError::read_only,"Reload a valid saved-pose file before saving");
        if(auto result=storage_detail::validate(poses,next);!result)return result;
        const auto encoded=storage_detail::encode(poses,next);storage_detail::file::Snapshot committed;
        if(auto result=storage_detail::file::commit_bytes(path_,snapshot_,encoded,committed);!result)
        {if(result.code==StoreError::external_change)writable_=false;return result;}
        poses_.swap(poses);snapshot_.bytes.swap(committed.bytes);snapshot_.exists=committed.exists;snapshot_.info=committed.info;next_=next;
        return {StoreError::none,{},id};
    }
    std::filesystem::path path_;
    storage_detail::file::Snapshot snapshot_;
    std::vector<StoredPose> poses_;
    std::uint64_t next_=1;
    bool loaded_=false,writable_=false;
};
}
