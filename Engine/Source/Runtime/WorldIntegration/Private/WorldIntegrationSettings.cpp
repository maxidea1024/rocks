#include <Config/ConfigContext.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

#include "Components/SkinnedMeshSettings.h"
#include "Physics/RagdollSettings.h"
#include "RenderLodSettings.h"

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

namespace render_lod_settings {

constinit CVar<int32> ForceLodVar =
    cvar::Var("render.force_lod", DefaultForceLod)
        .Help("Forces every synced mesh to this LOD when 0 or greater; -1 disables (UE "
              "r.ForceLOD).");

} // namespace render_lod_settings

namespace ragdoll_settings {

constinit CVar<bool> RagdollEnabledVar =
    cvar::Var("physics.ragdoll.enabled", DefaultRagdollEnabled)
        .Help("Creates every physics asset body of skeletal meshes; false creates only the root "
              "body. Read when the physics state is created (UE p.RagdollPhysics).");

} // namespace ragdoll_settings

Result<void> RegisterWorldIntegrationSettings(config::ConfigContext& context) noexcept {
    return context.Register(skinned_mesh_settings::LodBiasVar,
                            skinned_mesh_settings::MorphTargetMaxBlendWeightVar,
                            render_lod_settings::ForceLodVar, ragdoll_settings::RagdollEnabledVar);
}

} // namespace rocks
