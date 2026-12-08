#pragma once

#include "native_face_store.hpp"

namespace native_face
{
// Explicit UI-thread export. Never called from the animation consumer and
// never overwrites an existing diagnostic. Partial records carry null missing
// groups so an analysis tool cannot accidentally skin them as zero matrices.
inline StoreResult write_diagnostic(const std::filesystem::path &path,const Snapshot &snapshot)
{
    namespace file=storage_detail::file;
    const auto &status=snapshot.status;
    if((status.state!=State::complete&&status.state!=State::partial)||(status.segments&~required_segments)||
        (status.state==State::complete&&!status.can_save())||path.empty())
        return storage_detail::fail(StoreError::invalid_data,"No completed native-face diagnostic is available");
    const bool has_base=(status.segments&1)!=0;
    if(has_base&&(!valid_fingerprint(snapshot.native.fingerprint)||snapshot.native.fingerprint!=snapshot.expression.fingerprint||!valid_solved(snapshot.final_head)))
        return storage_detail::fail(StoreError::invalid_data,"Invalid diagnostic hierarchy identity");
    if(has_base)for(float control:snapshot.native.material_controls)if(!std::isfinite(control))
        return storage_detail::fail(StoreError::invalid_data,"Invalid diagnostic material value");
    for(std::size_t i=0;i<slots().size();++i)if(status.segments&(1u<<slots()[i].segment))
        if(!valid_joint(snapshot.native.joints[i])||!valid_joint(snapshot.expression.joints[i])||!valid_solved(snapshot.final_solved[i]))
            return storage_detail::fail(StoreError::invalid_data,"Invalid diagnostic face data");
    std::string text="{\n  \"schema\": 1,\n  \"game_sha256\": \"";text+=game_sha256;
    text+="\",\n  \"source_version\": \"";text+=source_version;
    text+="\",\n  \"epoch\": "+std::to_string(status.epoch)+",\n  \"request_id\": "+std::to_string(status.request_id);
    text+=",\n  \"update_serial\": "+std::to_string(status.update_serial)+",\n  \"expression_index\": "+std::to_string(status.expression_index);
    text+=",\n  \"frame_cache_key\": "+std::to_string(status.frame_key);
    text+=",\n  \"native_saved_id\": "+std::to_string(status.native_saved_id);
    text+=",\n  \"segments\": "+std::to_string(status.segments)+",\n  \"complete\": "+(status.can_save()?std::string("true"):std::string("false"));
    text+=",\n  \"hierarchy_id\": "+std::to_string(snapshot.native.fingerprint.hierarchy_id)+",\n  \"bind_sha256\": ";
    if(has_base)file::quoted(text,storage_detail::digest_text(snapshot.native.fingerprint.bind_sha256));else text+="null";
    auto array=[&](const auto &values)
    {
        text+='[';bool first=true;
        for(float value:values){if(!first)text+=',';file::append_float(text,value);first=false;}text+=']';
    };
    text+=",\n  \"final_head\": ";if(has_base)array(snapshot.final_head.values);else text+="null";
    text+=",\n  \"material_controls\": [";
    for(std::size_t i=0;i<control_inputs.size();++i)
    {
        if(i)text+=',';text+="\n    {\"input\": "+std::to_string(control_inputs[i])+", \"native\": ";
        if(has_base)file::append_float(text,snapshot.native.material_controls[i]);else text+="null";
        text+='}';
    }
    text+="\n  ],\n  \"joints\": [";
    for(std::size_t i=0;i<slots().size();++i)
    {
        const auto &slot=slots()[i];const bool present=(status.segments&(1u<<slot.segment))!=0;
        if(i)text+=',';text+="\n    {\"segment\": "+std::to_string(slot.segment)+", \"input\": "+std::to_string(slot.input)+", \"named\": "+std::to_string(slot.named);
        text+=", \"native\": ";if(present)array(snapshot.native.joints[i].values);else text+="null";
        text+=", \"expression\": ";if(present)array(snapshot.expression.joints[i].values);else text+="null";
        text+=", \"final_solved\": ";if(present)array(snapshot.final_solved[i].values);else text+="null";
        text+='}';
    }
    text+="\n  ]\n}\n";
    std::error_code error;const auto absolute=std::filesystem::absolute(path,error).lexically_normal();
    if(error)return storage_detail::fail(StoreError::io_error,"Cannot resolve native-face diagnostic path");
    file::Snapshot expected,committed;
    if(auto result=file::read(absolute,expected);!result)return result;
    if(expected.exists)return storage_detail::fail(StoreError::invalid_data,"Choose a new diagnostic filename; existing evidence is preserved");
    return file::commit_bytes(absolute,expected,text,committed);
}
}
