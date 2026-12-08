#pragma once
#include "pose_editor_store.hpp"

namespace native_body
{
inline bool export_identity(const pose_editor::StoredPose &pose,std::string &result)
{
    if(!pose.id||pose.id==UINT64_MAX||!pose_editor::storage_detail::valid_record(pose.record))return false;
    const auto file=pose_editor::storage_detail::encode({pose},pose.id+1);
    const auto start=file.find("\nPOSE ");if(start==std::string::npos)return false;
    const auto bytes=std::string_view(file).substr(start+1);
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    bool okay=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(okay)okay=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    if(okay)okay=BCryptHashData(hash,reinterpret_cast<PUCHAR>(const_cast<char *>(bytes.data())),static_cast<ULONG>(bytes.size()),0)>=0;
    std::array<std::uint8_t,32> digest{};
    if(okay)okay=BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
    if(hash)BCryptDestroyHash(hash);
    if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
    if(okay)result=pose_editor::storage_detail::digest_text(digest);
    return okay;
}
}
