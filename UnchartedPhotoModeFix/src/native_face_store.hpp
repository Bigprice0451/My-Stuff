#pragma once

#include "native_face_capture.hpp"
#include "camera_bookmarks.hpp"

namespace native_face
{
// UI-thread storage, with no internal lock. Native threads only publish copied
// Capture values. This stores exact native recipes, not DAZ-compatible presets.
// Reuse the camera store's single authoritative atomic IO/backup implementation.
using StoreError=camera_bookmarks::Error;
using StoreResult=camera_bookmarks::Result;
inline constexpr std::size_t saved_face_limit=32;
struct StoredFace
{
    std::uint64_t id=0;
    std::string name,thumbnail;
    Recipe recipe;
};
namespace storage_detail
{
namespace file=camera_bookmarks::detail;
inline StoreResult fail(StoreError error,std::string message){return {error,std::move(message),0};}
inline bool valid_thumbnail(std::string_view name)
{
    // Images live beside the store. Reject paths, device names, ADS and any
    // ambiguous Windows basename. An empty name means no thumbnail yet.
    if(name.empty())return true;
    if(name.size()>96||!name.ends_with(".png"))return false;
    const auto stem=name.substr(0,name.size()-4);
    if(stem.empty()||stem=="."||stem=="..")return false;
    for(char c:stem)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;
    std::string upper(stem);for(char &c:upper)if(c>='a'&&c<='z')c=static_cast<char>(c-'a'+'A');
    if(upper=="CON"||upper=="PRN"||upper=="AUX"||upper=="NUL")return false;
    if(upper.size()==4&&(upper.starts_with("COM")||upper.starts_with("LPT"))&&upper[3]>='1'&&upper[3]<='9')return false;
    return true;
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
inline StoreResult validate(const std::vector<StoredFace> &faces,std::uint64_t next)
{
    if(!next)return fail(StoreError::invalid_data,"Next saved-expression ID must be nonzero");
    if(faces.size()>saved_face_limit)return fail(StoreError::limit_reached,"The saved native-expression limit is 32");
    for(std::size_t i=0;i<faces.size();++i)
    {
        const auto &face=faces[i];
        if(!face.id||face.id>=next||!file::valid_text(face.name,160)||!valid_thumbnail(face.thumbnail)||!valid_recipe(face.recipe))
            return fail(StoreError::invalid_data,"Invalid native-expression record");
        for(std::size_t j=0;j<i;++j)
        {
            if(face.id==faces[j].id)return fail(StoreError::invalid_data,"Duplicate native-expression ID");
            if(camera_bookmarks::same_name(face.name,faces[j].name))return fail(StoreError::name_exists,"A saved expression already uses that name");
        }
    }
    return {};
}
inline StoreResult decode(std::string_view text,std::vector<StoredFace> &faces,std::uint64_t &next)
{
    if(text.starts_with("\xEF\xBB\xBF"))text.remove_prefix(3);
    std::string_view row;
    if(!file::next_line(text,row)||row!="UNCHARTED_NATIVE_FACES 1")return fail(StoreError::invalid_data,"Unsupported native-expression file header");
    if(!file::next_line(text,row)||row!=std::string("GAME ")+game_sha256)return fail(StoreError::invalid_data,"Saved expression targets a different game build");
    if(!file::next_line(text,row)||row!=std::string("SOURCE ")+source_version)return fail(StoreError::invalid_data,"Unsupported native-expression source version");
    if(!file::next_line(text,row))return fail(StoreError::invalid_data,"Missing next native-expression ID");
    file::Line header{row};std::uint64_t parsed_next=0;
    if(header.token()!="NEXT_ID"||!file::number(header,parsed_next)||!header.end())return fail(StoreError::invalid_data,"Invalid next native-expression ID");
    std::vector<StoredFace> parsed;
    while(file::next_line(text,row))
    {
        file::Line line{row};line.space();if(line.remaining.empty()||line.remaining.front()=='#')continue;
        StoredFace face;
        if(line.token()!="FACE"||!file::number(line,face.id)||!line.quoted(face.name)||!line.quoted(face.thumbnail)||!line.end())
            return fail(StoreError::invalid_data,"Malformed native-expression header");
        if(!file::next_line(text,row))return fail(StoreError::invalid_data,"Missing hierarchy fingerprint");
        file::Line fingerprint{row};
        if(fingerprint.token()!="HIERARCHY"||!file::number(fingerprint,face.recipe.fingerprint.hierarchy_id)||
            !digest_bytes(fingerprint.token(),face.recipe.fingerprint.bind_sha256)||!fingerprint.end())
            return fail(StoreError::invalid_data,"Invalid native hierarchy fingerprint");
        for(std::size_t i=0;i<slots().size();++i)
        {
            if(!file::next_line(text,row))return fail(StoreError::invalid_data,"Incomplete native-expression joint array");
            file::Line joint{row};unsigned input=0;
            if(joint.token()!="JOINT"||!file::number(joint,input)||input!=slots()[i].input)
                return fail(StoreError::invalid_data,"Native-expression joint ownership/order changed");
            for(float &value:face.recipe.joints[i].values)if(!file::number(joint,value))return fail(StoreError::invalid_data,"Invalid native-expression joint value");
            if(!joint.end())return fail(StoreError::invalid_data,"Extra native-expression joint values");
        }
        for(std::size_t i=0;i<control_inputs.size();++i)
        {
            if(!file::next_line(text,row))return fail(StoreError::invalid_data,"Incomplete native-expression material controls");
            file::Line control{row};unsigned input=0;
            if(control.token()!="CONTROL"||!file::number(control,input)||input!=control_inputs[i]||
                !file::number(control,face.recipe.material_controls[i])||!control.end())
                return fail(StoreError::invalid_data,"Native-expression control ownership/order changed");
        }
        if(!file::next_line(text,row)||row!="END_FACE")return fail(StoreError::invalid_data,"Missing native-expression terminator");
        parsed.push_back(std::move(face));
        if(parsed.size()>saved_face_limit)return fail(StoreError::limit_reached,"Too many saved native expressions");
    }
    if(auto result=validate(parsed,parsed_next);!result)return result;
    faces.swap(parsed);next=parsed_next;return {};
}
inline std::string encode(const std::vector<StoredFace> &faces,std::uint64_t next)
{
    std::string text=std::string("UNCHARTED_NATIVE_FACES 1\nGAME ")+game_sha256+"\nSOURCE "+source_version+"\nNEXT_ID "+std::to_string(next)+"\n";
    for(const auto &face:faces)
    {
        text+="FACE "+std::to_string(face.id)+" ";file::quoted(text,face.name);text+=' ';file::quoted(text,face.thumbnail);text+='\n';
        text+="HIERARCHY "+std::to_string(face.recipe.fingerprint.hierarchy_id)+" "+digest_text(face.recipe.fingerprint.bind_sha256)+"\n";
        for(std::size_t i=0;i<slots().size();++i)
        {
            text+="JOINT "+std::to_string(slots()[i].input);
            for(float value:face.recipe.joints[i].values)file::append_float(text,value);
            text+='\n';
        }
        for(std::size_t i=0;i<control_inputs.size();++i)
        {text+="CONTROL "+std::to_string(control_inputs[i]);file::append_float(text,face.recipe.material_controls[i]);text+='\n';}
        text+="END_FACE\n";
    }
    return text;
}
}

class Store
{
    template<class T> static auto find_id(T &faces,std::uint64_t id)
    {return std::find_if(faces.begin(),faces.end(),[&](const auto &face){return face.id==id;});}
public:
    StoreResult load(const std::filesystem::path &path)
    {
        if(path.empty()){writable_=false;return storage_detail::fail(StoreError::invalid_data,"Saved-expression path is empty");}
        std::error_code error;const auto absolute=std::filesystem::absolute(path,error).lexically_normal();
        if(error){writable_=false;return storage_detail::fail(StoreError::io_error,"Cannot resolve saved-expression path");}
        storage_detail::file::Snapshot snapshot;auto result=storage_detail::file::read(absolute,snapshot);
        std::vector<StoredFace> faces;std::uint64_t next=1;
        if(result&&snapshot.exists)result=storage_detail::decode(snapshot.bytes,faces,next);
        if(!result){writable_=false;return result;}
        path_=absolute;snapshot_=std::move(snapshot);faces_.swap(faces);next_=next;loaded_=writable_=true;return {};
    }
    bool can_save() const {return loaded_&&writable_;}
    std::filesystem::path path() const {return path_;}
    std::size_t size() const {return faces_.size();}
    std::vector<StoredFace> list() const {return faces_;}
    // ReShade-thread menu view only: no recipe copies or allocation each
    // frame. Borrowed entries expire at the next successful store mutation;
    // animation commands must still copy the selected recipe synchronously.
    const std::vector<StoredFace> &entries() const {return faces_;}
    std::optional<std::string> display_name(std::uint64_t id) const
    {const auto found=find_id(faces_,id);return found==faces_.end()?std::nullopt:std::optional<std::string>(found->name);}
    std::optional<StoredFace> find(std::uint64_t id) const
    {const auto found=find_id(faces_,id);return found==faces_.end()?std::nullopt:std::optional<StoredFace>(*found);}
    StoreResult save_native(std::string name,const Snapshot &snapshot,std::string thumbnail={})
    {
        if(!snapshot.status.can_save())return storage_detail::fail(StoreError::invalid_data,"Wait for a complete frozen native face before saving");
        if(next_==std::numeric_limits<std::uint64_t>::max())return storage_detail::fail(StoreError::id_exhausted,"Saved-expression IDs are exhausted");
        auto faces=faces_;faces.push_back({next_,std::move(name),std::move(thumbnail),snapshot.native});
        return commit(std::move(faces),next_+1,next_);
    }
    StoreResult rename(std::uint64_t id,std::string name)
    {
        auto faces=faces_;const auto found=find_id(faces,id);
        if(found==faces.end())return storage_detail::fail(StoreError::not_found,"Saved expression no longer exists");
        found->name=std::move(name);return commit(std::move(faces),next_,id);
    }
    StoreResult set_thumbnail(std::uint64_t id,std::string thumbnail)
    {
        auto faces=faces_;const auto found=find_id(faces,id);
        if(found==faces.end())return storage_detail::fail(StoreError::not_found,"Saved expression no longer exists");
        found->thumbnail=std::move(thumbnail);return commit(std::move(faces),next_,id);
    }
    StoreResult remove(std::uint64_t id)
    {
        auto faces=faces_;const auto found=find_id(faces,id);
        if(found==faces.end())return storage_detail::fail(StoreError::not_found,"Saved expression no longer exists");
        faces.erase(found);return commit(std::move(faces),next_,id);
    }
private:
    StoreResult commit(std::vector<StoredFace> faces,std::uint64_t next,std::uint64_t id)
    {
        if(!loaded_)return storage_detail::fail(StoreError::not_loaded,"Load saved expressions before saving");
        if(!writable_)return storage_detail::fail(StoreError::read_only,"Reload a valid saved-expression file before saving");
        if(auto result=storage_detail::validate(faces,next);!result)return result;
        const auto encoded=storage_detail::encode(faces,next);
        if(encoded.size()>2u*1024u*1024u)return storage_detail::fail(StoreError::limit_reached,"Saved-expression file exceeds 2 MiB");
        storage_detail::file::Snapshot committed;
        if(auto result=storage_detail::file::commit_bytes(path_,snapshot_,encoded,committed);!result)
        {if(result.code==StoreError::external_change)writable_=false;return result;}
        faces_.swap(faces);snapshot_=std::move(committed);next_=next;return {StoreError::none,{},id};
    }
    std::filesystem::path path_;
    storage_detail::file::Snapshot snapshot_;
    std::vector<StoredFace> faces_;
    std::uint64_t next_=1;
    bool loaded_=false,writable_=false;
};
}
