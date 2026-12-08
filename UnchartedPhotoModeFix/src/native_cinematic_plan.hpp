#pragma once
#include "native_cinematic_links.hpp"

namespace native_cinematic_scene
{
// A scene transaction is bounded by the native scheduler's 64-member cohort.
// Each participating process still retains its full, independently checked
// scene record. Actor duplicates across processes are rejected, not decoded
// twice through different cinematic owners.
struct Batch
{
    LinkedProcesses links{};
    std::array<Snapshot,max_linked_processes> scenes{};
    std::uint32_t actors = 0;
    bool operator==(const Batch &) const = default;
    void clear()
    {
        // Keep initialization to one small scene at a time. Assigning a whole
        // Batch{} makes this compiler materialize a 46KB temporary on the stack.
        links={};actors=0;for(auto &scene:scenes)scene={};
    }
};

inline bool same_lifetime(const Actor &a,const Actor &b)
{
    auto left=a,right=b;
    left.seconds=right.seconds=0;
    left.normalized=right.normalized=0;
    return left==right;
}

inline bool same_lifetime(const Snapshot &a,const Snapshot &b)
{
    auto left=a,right=b;
    left.seconds=right.seconds=0;
    for(std::size_t i=0;i<max_actors;++i)
    {
        if(!same_lifetime(left.actors[i],right.actors[i]))return false;
        left.actors[i]={};right.actors[i]={};
    }
    return left==right;
}

inline bool same_lifetime(const Batch &a,const Batch &b)
{
    if(a.links!=b.links||a.actors!=b.actors)return false;
    for(std::size_t i=0;i<a.links.count;++i)
        if(!same_lifetime(a.scenes[i],b.scenes[i]))return false;
    return true;
}

namespace detail
{
template<class Reader>
bool batch_once_into(std::uintptr_t base,std::size_t size,Reader &read,Batch &out,RegistryWorkspace &registry)
{
    const auto current=read_current(base,size,read);
    if(!current)return false;
    const auto links=read_linked_processes(base,size,current.snapshot->process_handle,read,registry);
    if(!links)return false;
    out.clear();out.links=*links;out.scenes[0]=*current.snapshot;
    for(std::size_t i=0;i<out.links.count;++i)
    {
        if(i)
        {
            const auto linked=read_process(base,size,out.links.handles[i],read);
            // An inactive slave is explicitly rejected. Retaining it without a
            // worker would let a concurrent activation escape this transaction.
            if(!linked)return false;
            out.scenes[i]=*linked.snapshot;
        }
        const auto &scene=out.scenes[i];
        if(scene.manager_current_handle!=out.scenes[0].manager_current_handle||
           (i&&scene.slave_parent!=out.scenes[0].process_handle)||
           scene.actor_count>max_actors-out.actors)return false;
        for(std::size_t actor=0;actor<scene.actor_count;++actor)
            for(std::size_t previous=0;previous<i;++previous)
                for(std::size_t old=0;old<out.scenes[previous].actor_count;++old)
                    if(scene.actors[actor].actor==out.scenes[previous].actors[old].actor)
                        return false;
        out.actors+=scene.actor_count;
    }
    return true;
}
}

// Native worker callers supply serialized, retained workspaces. Returning two
// complete eight-process batches by value can consume hundreds of kilobytes
// through nested preflight calls on an engine thread with a limited stack.
template<class Reader>
bool read_batch_into(std::uintptr_t base,std::size_t size,Reader &&read,Batch &out,Batch &confirmation,RegistryWorkspace &registry)
{
    return &out!=&confirmation&&detail::batch_once_into(base,size,read,out,registry)&&
        detail::batch_once_into(base,size,read,confirmation,registry)&&out==confirmation;
}

template<class Reader>
std::optional<Batch> read_batch(std::uintptr_t base,std::size_t size,Reader &&read)
{
    Batch first{},second{};
    RegistryWorkspace registry{};
    if(!read_batch_into(base,size,read,first,second,registry))return std::nullopt;
    return first;
}

// The existing absolute-time receiver restarts animation/streaming whenever
// it crosses a sequence boundary. The current transaction is deliberately
// restricted to a loaded sequence in EVERY actor, not only the master. Native
// float boundaries are read twice and converted in the same precision as the
// original receiver; no animation or global clock is modified here.
template<class Reader>
bool target_in_loaded_sequences(const Batch &batch,float seconds,Reader &&read)
{
    if(!batch.links.count||!batch.actors||!std::isfinite(seconds)||seconds<0)return false;
    constexpr float tick_seconds=std::bit_cast<float>(std::uint32_t{0x2B5A740E});
    for(std::size_t i=0;i<batch.links.count;++i)
        for(std::size_t j=0;j<batch.scenes[i].actor_count;++j)
        {
            const auto &actor=batch.scenes[i].actors[j];
            std::array<std::int64_t,2> first{},second{};
            const auto offset=0x1A0+actor.sequence*8;
            if(!detail::field(read,actor.chain,offset,first)||
               !detail::field(read,actor.chain,offset,second)||first!=second||
               first[0]<0||first[1]<=first[0])return false;
            const float start=static_cast<float>(first[0])*tick_seconds;
            const float end=static_cast<float>(first[1])*tick_seconds;
            if(!std::isfinite(start)||!std::isfinite(end)||seconds<start||seconds>=end)return false;
        }
    return true;
}
}
