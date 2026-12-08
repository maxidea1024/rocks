#include <Config/ConfigContext.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

#include "Components/SkinnedMeshSettings.h"

namespace rocks {

namespace skinned_mesh_settings {

constinit CVar<int32> LodBiasVar =
    cvar::Var("render.skeletal_mesh.lod_bias", DefaultLodBias)
        .Help("LOD bias added to the render-desired LOD of skinned meshes (UE "
              "r.SkeletalMeshLODBias).");

constinit CVar<float> MorphTargetMaxBlendWeightVar =
    cvar::Var("render.morph_target.max_blend_weight", DefaultMorphTargetMaxBlendWeight)
        .Help("Largest morph target weight magnitude; larger weights are clamped (UE "
              "r.MorphTarget.MaxBlendWeight).");

} // namespace skinned_mesh_settings

Result<void> RegisterWorldIntegrationSettings(config::ConfigContext& context) noexcept {
    return context.Register(skinned_mesh_settings::LodBiasVar,
                            skinned_mesh_settings::MorphTargetMaxBlendWeightVar);
}

} // namespace rocks
