// Native read-only constants for the isolated range-builder test.
#pragma once
inline void fill_shadow_constants(std::uintptr_t base) {
    {const unsigned char data[]={0x00,0x00,0x00,0x3f};
     std::memcpy(reinterpret_cast<void *>(base+0x2a900d4),data,sizeof(data));}
    {const unsigned char data[]={0x0a,0xd7,0x23,0x3c};
     std::memcpy(reinterpret_cast<void *>(base+0x2a8fd00),data,sizeof(data));}
    {const unsigned char data[]={0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x7f,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x7f};
     std::memcpy(reinterpret_cast<void *>(base+0x2a952b0),data,sizeof(data));}
    {const unsigned char data[]={0xcd,0xcc,0xcc,0x3d};
     std::memcpy(reinterpret_cast<void *>(base+0x2a8fe40),data,sizeof(data));}
}
