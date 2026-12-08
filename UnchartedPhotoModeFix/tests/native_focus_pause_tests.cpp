#include "../src/native_focus_pause_patch.hpp"
#include <cstdlib>
#include <iostream>

namespace
{
constexpr std::uintptr_t base=0x140000000;
std::uintptr_t corrupt=0, unreadable=0;
std::uint8_t corruption=1;
std::size_t reads=0,checks=0;
void require(bool value)
{
    ++checks;
    if(!value) { std::cerr<<"Focus patch check failed: "<<checks<<'\n'; std::exit(1); }
}
bool read(std::uintptr_t address,void *out,std::size_t size)
{
    ++reads;
    if(address==unreadable)return false;
    for(const auto &guard:native_focus_pause::guards)
        if(address==base+guard.rva && size==guard.size)
        {
            std::memcpy(out,guard.bytes.data(),size);
            if(corrupt>=address && corrupt-address<size)
                static_cast<std::uint8_t *>(out)[corrupt-address]^=corruption;
            return true;
        }
    return false;
}
}
int main()
{
    using namespace native_focus_pause;
    const Patch sentinel{0xDEADBEEF,0xAA,0xBB};
    auto patch=sentinel;
    require(prepare(base,image_size,true,read,patch));
    require(patch==Patch{base+patch_rva,5,0});
    require(reads==std::size(guards));
    const auto reject=[&](std::uintptr_t address,std::size_t size,bool hash,Reader reader)
    {
        patch=sentinel;
        require(!prepare(address,size,hash,reader,patch));
        require(patch==sentinel);
    };
    for(const auto &guard:guards)
    {
        unreadable=base+guard.rva;
        reject(base,image_size,true,read);
        unreadable=0;
        for(std::size_t byte=0;byte<guard.size;++byte)
        {
            corrupt=base+guard.rva+byte;
            reject(base,image_size,true,read);
        }
    }
    corrupt=0;
    reads=0;
    reject(base,image_size,false,read);
    reject(base,image_size-1,true,read);
    reject(base,image_size+1,true,read);
    reject(0,image_size,true,read);
    reject(0xFFFF,image_size,true,read);
    reject(std::numeric_limits<std::uintptr_t>::max()-image_size+1,image_size,true,read);
    reject(base,image_size,true,nullptr);
    require(reads==0);
    // Already patched / third-party code is not accepted as native original.
    corrupt=base+patch_rva;
    corruption=5;
    reject(base,image_size,true,read);
    std::cout<<"Native focus pause descriptor: "<<checks<<" checks passed\n";
}
