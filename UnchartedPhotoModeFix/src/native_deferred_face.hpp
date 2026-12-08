#pragma once

// Owner validation for the native deferred animation job. No engine calls,
// hooks, locks, or writes live here. The host scopes this data to one original
// job invocation and still holds its normal complete-interpreter release gate.
#include "native_photo_freeze.hpp"
#include "expression_pose_layout.generated.hpp"
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>

namespace native_face::deferred
{
inline constexpr std::uintptr_t job_rva=0x1A93640;
inline constexpr std::size_t maximum_records=16,maximum_command_words=4096;
struct CommandList
{
    std::uintptr_t commands=0;
    std::uint32_t capacity=0,words=0,highest_slot=0,reserved=0;
    std::uintptr_t pending_group=0;
    bool operator==(const CommandList &) const=default;
};
struct Record
{
    std::uintptr_t data=0,lists=0,controls=0,skeleton=0;
    std::uint32_t needed=0,processed=0;
    std::uintptr_t cached_output=0,previous_output=0,skin_output=0,previous_skin_output=0,output_lock=0,unused=0;
    std::uint32_t flags=0,padding=0;
};
struct Context
{
    std::uintptr_t skeleton=0,secondary=0,root=0,controls=0;
    std::uint32_t flags=0;
};
static_assert(sizeof(CommandList)==32 && sizeof(Record)==96);
static_assert(offsetof(Record,needed)==0x20 && offsetof(Record,output_lock)==0x48);
static_assert(offsetof(Context,root)==0x10 && offsetof(Context,flags)==0x20);

inline bool pointer(std::uintptr_t value,std::size_t bytes=1)
{
    return value>=0x10000 && value<=std::numeric_limits<std::uintptr_t>::max()-bytes;
}
inline std::uintptr_t pair(std::span<const std::uint32_t> words,std::size_t index)
{return std::uintptr_t{words[index]}|(std::uintptr_t{words[index+1]}<<32);}

// Opcode26 stores native skin/cache results for a named-node interval. Its
// cache base identifies the frame even when immediate and deferred consumers
// use different context structures. Opcode16 is the verified217B630 call.
struct Output
{
    std::uintptr_t cache=0,skin=0,lock=0;
    bool operator==(const Output &) const=default;
};
inline Output inspect_commands(std::span<const std::uint32_t> words,std::uint32_t segment)
{
    if(segment>=8||words.empty()||words.size()>maximum_command_words)return {};
    const auto &group=expression_pose::layout::segments[segment];
    Output output{};unsigned hierarchies=0,exports=0;
    for(std::size_t offset=0;offset<words.size();)
    {
        const auto opcode=words[offset]&0xFFFF,count=words[offset]>>16;
        if(opcode>36||count<2||count>words.size()-offset)return {};
        const auto command=words.subspan(offset,count);
        if(opcode==16)
        {
            if(count!=2||++hierarchies!=1)return {};
        }
        if(opcode==26)
        {
            if(count!=10||++exports!=1||command[8]!=group.named_start||command[9]!=group.named_count)return {};
            const auto offset_bytes=std::uintptr_t{group.named_start}*48;
            const auto cache=pair(command,2),skin=pair(command,4),lock=pair(command,6);
            if(cache<offset_bytes||skin<offset_bytes||!pointer(lock,8))return {};
            output={cache-offset_bytes,skin-offset_bytes,lock};
            if(!pointer(output.cache,651*48)||!pointer(output.skin,651*48))return {};
        }
        if(opcode==5 && (count!=2||offset+count!=words.size()))return {};
        offset+=count;
    }
    return hierarchies==1&&exports==1 ? output : Output{};
}
inline Output read_output(const std::uint32_t *commands,std::uint32_t words,std::uint32_t segment)
{
    if(!commands||!words||words>maximum_command_words)return {};
    std::array<std::uint32_t,maximum_command_words> copied;
    SIZE_T count=0;
    if(!ReadProcessMemory(GetCurrentProcess(),commands,copied.data(),words*4,&count)||count!=words*4)return {};
    return inspect_commands({copied.data(),words},segment);
}

class Job
{
public:
    // A job holds at most16 records at+80 and its signed count at+100. Read
    // only the selected actor's full record/list; unrelated actors stay cheap.
    bool capture(std::uintptr_t address,std::uintptr_t data)
    {
        *this={};
        if(!pointer(address,0x104)||!pointer(data,0x380))return false;
        std::int32_t count=0;
        std::array<std::uintptr_t,maximum_records> records{};
        if(!native_photo::read(address+0x100,count)||count<1||count>16||
           !native_photo::read(address+0x80,records))return false;
        for(std::int32_t index=0;index<count;++index)
        {
            std::uintptr_t candidate=0;
            if(!native_photo::read(records[index],candidate)||candidate!=data)continue;
            if(record_address_)return false; // Ambiguous duplicate ownership.
            Record record{};
            if(!native_photo::read(records[index],record)||record.data!=data||
               !pointer(record.lists,8*32)||!pointer(record.controls,27*4)||
               !pointer(record.skeleton,0x48)||record.output_lock!=data+0x220||
               !pointer(record.cached_output,651*48)||!pointer(record.skin_output,651*48)||
               (record.flags&3)!=2)return false;
            if(!native_photo::read(record.lists,lists_))return false;
            record_address_=records[index];record_=record;
        }
        return record_address_!=0;
    }
    Output match(const void *context,const std::uint32_t *commands,std::uint32_t words,
                 std::uint32_t segment,std::uintptr_t data,std::uintptr_t skeleton) const
    {
        if(!record_address_||segment<4||segment>6||record_.data!=data||record_.skeleton!=skeleton)return {};
        Context actual{};
        if(!native_photo::read(reinterpret_cast<std::uintptr_t>(context),actual)||
           actual.skeleton!=skeleton||actual.secondary||actual.root||actual.controls!=record_.controls||actual.flags!=1)return {};
        const auto &list=lists_[segment];
        if(list.commands!=reinterpret_cast<std::uintptr_t>(commands)||list.words!=words||
           words>list.capacity||list.capacity>maximum_command_words)return {};
        Record current{};CommandList current_list{};
        if(!native_photo::read(record_address_,current)||
           !native_photo::read(record_.lists+segment*32,current_list)||current_list!=list||
           current.data!=data||current.skeleton!=skeleton||current.lists!=record_.lists||
           current.controls!=record_.controls||current.output_lock!=record_.output_lock||
           current.cached_output!=record_.cached_output||current.skin_output!=record_.skin_output||
           !(current.needed&(1u<<segment))||(current.processed&(1u<<segment)))return {};
        const auto output=read_output(commands,words,segment);
        return output==Output{record_.cached_output,record_.skin_output,record_.output_lock} ? output : Output{};
    }
private:
    std::uintptr_t record_address_=0;
    Record record_{};
    std::array<CommandList,8> lists_{};
};
}
