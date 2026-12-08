#pragma once
#include "native_face_store.hpp"
#include <bcrypt.h>
#include <bit>

namespace native_face
{
// Selection identity v1. Must match Face.selection_sha256() in the Python
// decoder. Hash only on an explicit export click, never while drawing a row.
inline bool export_identity(const StoredFace &face,std::string &result)
{
    result.clear();
    if(!face.id||!camera_bookmarks::detail::valid_text(face.name,160)||
        !storage_detail::valid_thumbnail(face.thumbnail)||!valid_recipe(face.recipe))return false;
    static_assert(std::endian::native==std::endian::little&&sizeof(float)==4);
    static_assert(sizeof(Joint)==48);
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    bool okay=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(okay)okay=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    const auto append=[&](const void *data,std::size_t count){
        if(okay&&count)okay=BCryptHashData(hash,reinterpret_cast<PUCHAR>(const_cast<void *>(data)),static_cast<ULONG>(count),0)>=0;
    };
    constexpr char domain[]="UNCHARTED_NATIVE_FACE_EXPORT_SELECTION_1";
    append(domain,sizeof(domain)); // Includes the NUL domain terminator.
    append(&face.id,sizeof(face.id));
    for(const auto *text:{&face.name,&face.thumbnail})
    {
        const auto length=static_cast<std::uint32_t>(text->size());
        append(&length,sizeof(length));append(text->data(),text->size());
    }
    const auto &recipe=face.recipe;
    append(recipe.fingerprint.bind_sha256.data(),recipe.fingerprint.bind_sha256.size());
    append(&recipe.fingerprint.hierarchy_id,sizeof(recipe.fingerprint.hierarchy_id));
    append(recipe.joints.data(),sizeof(recipe.joints));
    append(recipe.material_controls.data(),sizeof(recipe.material_controls));
    std::array<std::uint8_t,32> digest{};
    if(okay)okay=BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
    if(hash)BCryptDestroyHash(hash);
    if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
    if(okay)result=storage_detail::digest_text(digest);
    return okay;
}
}
