#pragma once

#include "native_face_capture.hpp"
#include <string>

namespace native_face
{
enum class PrepareResult { ready,invalid_recipe,different_hierarchy };
enum class ReplayState : std::uint8_t
{
    idle, queued, geometry_only, invalid_recipe, different_hierarchy, unavailable,
    geometry_and_materials
};
struct PreparedGeometry
{
    alignas(16) std::array<Joint,body_pose::joint_count> joints{};
};
struct ReplayValidation
{
    bool recipe_valid=true;
    expression_pose::JointValidation joint{};
    std::uint16_t input=std::numeric_limits<std::uint16_t>::max();
    explicit operator bool() const {return recipe_valid && static_cast<bool>(joint);}
};
inline ReplayValidation validate_replay(const Recipe &recipe)
{
    if(!valid_fingerprint(recipe.fingerprint))return {false};
    for(std::size_t index=0;index<slots().size();++index)
        if(const auto result=expression_pose::validate_joint_input(recipe.joints[index]);!result)
            return {true,result,slots()[index].input};
    for(float value:recipe.material_controls)
        if(!std::isfinite(value)||std::abs(value)>100000)return {false};
    return {};
}
inline std::string replay_validation_message(const ReplayValidation &validation)
{
    if(validation)return {};
    if(!validation.recipe_valid)return "The saved expression contains invalid fingerprint or material data and was not applied.";
    const char *reason="invalid data";
    switch(validation.joint.error)
    {
    case expression_pose::JointError::non_finite:reason="a non-finite value";break;
    case expression_pose::JointError::component_magnitude:reason="an excessive component value";break;
    case expression_pose::JointError::non_unit_rotation:reason="an invalid rotation length";break;
    case expression_pose::JointError::scale_range:reason="scale outside the supported numeric range";break;
    case expression_pose::JointError::translation_range:reason="translation outside the supported numeric range";break;
    case expression_pose::JointError::none:break;
    }
    return "Saved expression was not applied: facial input "+std::to_string(validation.input)+" has "+reason+".";
}

// Convert a copied native recipe to the already reviewed shared pose ABI.
// Unowned entries are inert identities; only the generated296-input mask can
// consume them. This does not apply material values or normalize native inputs.
inline PrepareResult prepare_geometry(const Recipe &recipe,const Fingerprint &current,
                                      PreparedGeometry &destination,ReplayValidation *validation=nullptr)
{
    const auto checked=validate_replay(recipe);
    if(validation)*validation=checked;
    if(!checked)return PrepareResult::invalid_recipe;
    if(!valid_fingerprint(current)||recipe.fingerprint!=current)return PrepareResult::different_hierarchy;
    PreparedGeometry prepared;
    for(auto &joint:prepared.joints)
        joint.values[0]=joint.values[1]=joint.values[2]=joint.values[7]=1;
    for(std::size_t index=0;index<slots().size();++index)
        prepared.joints[slots()[index].input]=recipe.joints[index];
    destination=prepared;
    return PrepareResult::ready;
}
}
