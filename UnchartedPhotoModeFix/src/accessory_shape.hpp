#pragma once
#include "accessory_pose.hpp"
#include "cloth_pose_mapping.generated.hpp"
#include <cstdint>
#include <optional>
#include <vector>

namespace accessory
{
// Native output skin records are three ROWS of four float32 values. They match
// Affine's column-vector mathematics directly: translation is at 3, 7, 11.
// They already include inverse bind. Do not use frame_affine() here: only the
// separate cloth frame constants use transposed row-vector storage.
// Evidence: original output shaders and native-accessory-palette-layout-20260907.json.
using SkinMatrix = std::array<float,12>;
static_assert(sizeof(SkinMatrix)==48);

enum class PaletteRig : std::uint8_t { hair, messy_hair, necklace, count };
inline constexpr std::size_t palette_rig_limit=static_cast<std::size_t>(PaletteRig::count);
inline constexpr std::size_t palette_joint_limit=[]
{
    std::size_t largest=0;
    for(const auto &rig:cloth_pose::mapping::rigs)largest=std::max(largest,std::size_t(rig.count));
    return largest;
}();

inline std::optional<PaletteRig> palette_rig(std::uint32_t identity)
{
    for(std::size_t index=0;index<palette_rig_limit;++index)
        if(cloth_pose::mapping::rigs[index].identity==identity)return static_cast<PaletteRig>(index);
    return {};
}
inline std::size_t palette_joint_count(std::uint32_t identity)
{
    const auto rig=palette_rig(identity);
    return rig?cloth_pose::mapping::rigs[static_cast<std::size_t>(*rig)].count:0;
}

struct RigPalette
{
    std::uint32_t identity=0;
    std::vector<SkinMatrix> matrices;
};
struct PaletteShape
{
    bool hair=true;
    // Hair captures every active owned hair rig together; necklace has one rig.
    // An absent hair variant is omitted, never filled with made-up matrices.
    std::vector<RigPalette> rigs;
};

inline bool valid_skin_matrix(const SkinMatrix &matrix)
{
    for(float value:matrix)if(!std::isfinite(value)||std::abs(value)>=100000)return false;
    return true;
}
inline bool valid_rig_palette(const RigPalette &palette)
{
    const auto count=palette_joint_count(palette.identity);
    if(!count||palette.matrices.size()!=count)return false;
    return std::all_of(palette.matrices.begin(),palette.matrices.end(),valid_skin_matrix);
}
inline bool valid_palette_shape(const PaletteShape &shape)
{
    if(shape.rigs.empty()||shape.rigs.size()>(shape.hair?2u:1u))return false;
    unsigned seen=0;
    for(const auto &palette:shape.rigs)
    {
        const auto rig=palette_rig(palette.identity);
        if(!rig||!valid_rig_palette(palette)||shape.hair==(*rig==PaletteRig::necklace))return false;
        const unsigned bit=1u<<static_cast<unsigned>(*rig);
        if(seen&bit)return false;
        seen|=bit;
    }
    return true;
}

inline bool skin_matrix_affine(const SkinMatrix &matrix,Affine &out)
{
    if(!valid_skin_matrix(matrix))return false;
    for(std::size_t index=0;index<matrix.size();++index)out.values[index]=matrix[index];
    return true;
}
inline bool affine_skin_matrix(const Affine &matrix,SkinMatrix &out)
{
    SkinMatrix candidate{};
    for(std::size_t index=0;index<candidate.size();++index)
    {
        if(!std::isfinite(matrix.values[index])||std::abs(matrix.values[index])>=100000)return false;
        candidate[index]=static_cast<float>(matrix.values[index]);
    }
    if(!valid_skin_matrix(candidate))return false;
    out=candidate;
    return true;
}

// Call only with a COMPLETE, fence-finished native palette and the matching
// object/anchor/placement copied when those GPU commands were recorded.
// Removing the current placement here prevents saved offsets being applied twice.
inline bool normalize_rig_palette(std::uint32_t identity,std::span<const SkinMatrix> model_palette,
                                  const Affine &object,const Affine &anchor,const Offset &captured_offset,
                                  RigPalette &out)
{
    const auto count=palette_joint_count(identity);
    if(!count||model_palette.size()!=count)return false;
    Affine anchor_to_object,placement,inverse_placement;
    if(!cloth_pose::relative_affine(anchor,object,anchor_to_object)||
       !offset_matrix(captured_offset,placement)||
       !cloth_pose::relative_affine(placement,accessory::identity,inverse_placement))return false;
    const auto normalization=cloth_pose::multiply(inverse_placement,anchor_to_object);
    RigPalette candidate;candidate.identity=identity;candidate.matrices.resize(count);
    for(std::size_t index=0;index<count;++index)
    {
        Affine matrix;
        if(!skin_matrix_affine(model_palette[index],matrix)||
           !affine_skin_matrix(cloth_pose::multiply(normalization,matrix),candidate.matrices[index]))return false;
    }
    out=std::move(candidate);
    return true;
}

// No allocations or large arrays on the native animation stack. Validate all
// results first, then fill the caller's private upload workspace.
inline bool replay_rig_palette(const RigPalette &palette,const Affine &object,const Affine &anchor,
                               const Offset &offset,std::span<SkinMatrix> out)
{
    if(!valid_rig_palette(palette)||out.size()!=palette.matrices.size())return false;
    Affine anchor_in_object,placement;
    if(!cloth_pose::relative_affine(object,anchor,anchor_in_object)||!offset_matrix(offset,placement))return false;
    const auto placement_in_object=cloth_pose::multiply(anchor_in_object,placement);
    for(unsigned pass=0;pass<2;++pass)
    for(std::size_t index=0;index<palette.matrices.size();++index)
    {
        Affine matrix;SkinMatrix candidate;
        if(!skin_matrix_affine(palette.matrices[index],matrix)||
           !affine_skin_matrix(cloth_pose::multiply(placement_in_object,matrix),candidate))return false;
        if(pass)out[index]=candidate;
    }
    return true;
}
}
