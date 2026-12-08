#pragma once
#include <Windows.h>
#include <bcrypt.h>
#include <array>
#include <cstring>

namespace dlss5_binary {
// This adapter is an explicit binary contract, not an API for arbitrary RenoDX versions.
inline bool backend_matches(HMODULE module) {
    wchar_t path[32768]{};
    if (!GetModuleFileNameW(module,path,32768)) return false;
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER size{};
    bool ok=GetFileSizeEx(file,&size) && size.QuadPart==3141632;
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    ok=ok && BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    ok=ok && BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    std::array<unsigned char,65536> buffer{};DWORD count=0;
    while(ok) {
        if(!ReadFile(file,buffer.data(),static_cast<DWORD>(buffer.size()),&count,nullptr)){ok=false;break;}
        if(!count)break;
        ok=BCryptHashData(hash,buffer.data(),count,0)>=0;
    }
    std::array<unsigned char,32> digest{};
    ok=ok && BCryptFinishHash(hash,digest.data(),32,0)>=0;
    constexpr unsigned char expected[]={0xdc,0xd9,0x38,0x81,0xe9,0x76,0xad,0x03,0x3d,0x83,0xc2,0xbb,0x01,0xf4,0xbc,0x3e,0x4d,0xdc,0x59,0xc1,0x5f,0xe0,0xdd,0x4c,0xa1,0x65,0xbc,0x5f,0xc7,0xd1,0xac,0x68};
    ok=ok && !std::memcmp(digest.data(),expected,32);
    if(hash)BCryptDestroyHash(hash);
    if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
    CloseHandle(file);return ok;
}
}
