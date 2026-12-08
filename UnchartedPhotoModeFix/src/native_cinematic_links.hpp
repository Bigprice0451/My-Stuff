#pragma once
#include "native_cinematic_scene.hpp"

namespace native_cinematic_scene
{
inline constexpr std::size_t max_linked_processes = 8;
inline constexpr std::size_t max_registry_nodes = 256;
struct LinkedProcesses
{
    std::array<Handle, max_linked_processes> handles{};
    std::uint32_t count = 0;
    bool operator==(const LinkedProcesses &) const = default;
};
namespace detail
{
struct RegistryNode
{
    std::uintptr_t object=0, vtable=0, indirect=0, child=0, sibling=0, type=0;
    std::uint32_t generation=0;
    std::uint8_t flags=0, dead=0;
    Handle parent{};
    bool operator==(const RegistryNode &) const = default;
};
struct RegistrySnapshot
{
    std::uintptr_t root=0;
    std::uint32_t class_index=0, count=0;
    std::array<RegistryNode, max_registry_nodes> nodes{};
    LinkedProcesses linked{};
    bool operator==(const RegistrySnapshot &) const = default;
    void clear()
    {root=0;class_index=count=0;linked={};for(auto &node:nodes)node={};}
};

template<class Reader>
bool registry_once(Reader &read,std::uintptr_t base,Handle target,RegistrySnapshot &out)
{
    if(!field(read,base,0x64670E0,out.root)||!out.root||
       !field(read,base,0x6AA1074,out.class_index)||out.class_index>=4096)return false;
    std::uintptr_t target_object=0;
    if(!resolve(read,target,target_object))return false;
    out.linked.handles[0]=target;out.linked.count=1;
    std::array<std::uintptr_t,max_registry_nodes> pending{};
    std::size_t depth=1;pending[0]=out.root;
    bool found_target=false;
    while(depth)
    {
        const auto object=pending[--depth];
        if(!object||out.count==max_registry_nodes)return false;
        for(std::size_t i=0;i<out.count;++i)if(out.nodes[i].object==object)return false;
        auto &n=out.nodes[out.count++];n.object=object;
        if(!field(read,object,0,n.vtable)||!field(read,object,0xA8,n.indirect)||!n.indirect||
           !field(read,object,0xBC,n.generation)||!field(read,object,0x88,n.child)||
           !field(read,object,0x90,n.sibling)||!field(read,object,0x30,n.type)||!n.type||
           !field(read,object,0x3C,n.flags)||!field(read,object,0x40,n.dead))return false;
        std::uintptr_t reciprocal=0;
        if(!field(read,n.indirect,8,reciprocal)||reciprocal!=object)return false;
        if(object!=out.root&&!n.generation)return false;
        std::uint64_t classes=0;
        if(!field(read,n.type,0x20+(out.class_index/64)*8,classes))return false;
        const bool cinematic=(classes&(std::uint64_t{1}<<(out.class_index%64)))!=0;
        if(cinematic&&(n.flags&1)&&!(n.dead&1))
        {
            if(!handle(read,object,0x1E0,n.parent))return false;
            const Handle own{n.indirect,n.generation};
            if(own==target)
            {
                if(n.vtable!=base+cinematic_state::detail::process_vtable_rva)return false;
                found_target=true;
            }
            else if(n.parent==target)
            {
                // The original visitor includes direct slaves of the selected
                // process. Do not silently omit an unsupported derived class.
                if(n.vtable!=base+cinematic_state::detail::process_vtable_rva||
                   out.linked.count==max_linked_processes)return false;
                out.linked.handles[out.linked.count++]=own;
            }
        }
        // The registry root's sibling is outside this traversal. Children and
        // siblings are native indirect links, not raw object pointers.
        if(object!=out.root&&n.sibling)
        {
            std::uintptr_t sibling=0;
            if(depth==pending.size()||!field(read,n.sibling,8,sibling)||!sibling)return false;
            pending[depth++]=sibling;
        }
        if(n.child)
        {
            std::uintptr_t child=0;
            if(depth==pending.size()||!field(read,n.child,8,child)||!child)return false;
            pending[depth++]=child;
        }
    }
    return found_target;
}
}

struct RegistryWorkspace
{
    detail::RegistrySnapshot first{},second{};
};

// Mirrors the same process-tree links and native class bit used by1623050 and
// 1E8CEB0. All eligible linked processes are returned, including an inactive
// slave that the client must explicitly classify before making a seek decision.
// No native registry lock or function is invoked by this inspection.
template<class Reader>
std::optional<LinkedProcesses> read_linked_processes(std::uintptr_t base,std::size_t image_size,
                                                    Handle target,Reader &&reader,RegistryWorkspace &workspace)
{
    if(!detail::supported(reader,base,image_size)||
       !detail::matches(reader,base,0x1E8E9F5,std::array<std::uint8_t,7>{0x48,0x8B,0x15,0xE4,0x86,0x5D,0x04})||
       !detail::matches(reader,base,0x1E8CEC5,std::array<std::uint8_t,7>{0x44,0x8B,0x0D,0xA8,0x41,0xC1,0x04}))return std::nullopt;
    workspace.first.clear();workspace.second.clear();
    if(!detail::registry_once(reader,base,target,workspace.first)||
       !detail::registry_once(reader,base,target,workspace.second)||workspace.first!=workspace.second)return std::nullopt;
    return workspace.first.linked;
}
template<class Reader>
std::optional<LinkedProcesses> read_linked_processes(std::uintptr_t base,std::size_t image_size,
                                                    Handle target,Reader &&reader)
{
    RegistryWorkspace workspace{};
    return read_linked_processes(base,image_size,target,reader,workspace);
}
}
