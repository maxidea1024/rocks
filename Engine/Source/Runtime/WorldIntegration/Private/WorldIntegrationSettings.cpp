#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <WorldIntegration/Components/PoseUpdateRateParameters.h>
#include <WorldIntegration/Rendering/LightmapPreviewLimits.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

#include "Components/SkeletalMeshClothSettings.h"
#include "Components/SkinnedMeshSettings.h"
#include "Physics/RagdollSettings.h"
#include "PoseUpdateRateSettings.h"
#include "RenderLodSettings.h"
#include "Rendering/IdleMovableCommands.h"
#include "Rendering/LightmapPreviewSettings.h"
#include "Rendering/PostProcessDefaultSettings.h"
#include "Rendering/ShadowSettings.h"
#include "Rendering/SparseVolumeStreamingSettings.h"

namespace rocks {

namespace {

// CVar는 설정 문맥이 묶인 스레드에서만 읽는다.
bool CanReadSettings() noexcept {
    return config::detail::CurrentBinding().snapshot != nullptr;
}

} // namespace

namespace skinned_mesh_settings {

constinit CVar<int32> LodBiasVar =
    cvar::Var("render.skeletal_mesh.lod_bias", DefaultLodBias)
        .Help("LOD bias added to the render-desired LOD of skinned meshes (UE "
              "r.SkeletalMeshLODBias).");

constinit CVar<float> MorphTargetMaxBlendWeightVar =
    cvar::Var("render.morph_target.max_blend_weight", DefaultMorphTargetMaxBlendWeight)
        .Help("Largest morph target weight magnitude; larger weights are clamped (UE "
              "r.MorphTarget.MaxBlendWeight).");

int32 LodBias() noexcept {
    return CanReadSettings() ? LodBiasVar.Get() : DefaultLodBias;
}

} // namespace skinned_mesh_settings

namespace pose_update_rate_settings {

constinit CVar<bool> EnabledVar =
    cvar::Var("animation_update_rate.enabled", DefaultEnabled)
        .Help("Lets skeletal meshes that enable update rate optimizations skip pose evaluations by "
              "screen size (UE a.URO.Enable).");

constinit CVar<double> VisibilityMarginVar =
    cvar::Var("animation_update_rate.visibility_margin", DefaultVisibilityMargin)
        .Help("Distance outside of a view at which a mesh still counts as on screen, in "
              "centimeters.")
        .Range(0.0, 1.0e6);

constinit CVar<bool> InterpolationVar =
    cvar::Var("animation_update_rate.interpolation", DefaultInterpolation)
        .Help("Interpolates between the evaluations; false holds the pose instead (UE "
              "a.URO.DisableInterpolation).");

constinit CVar<bool> DebugDrawVar =
    cvar::Var("animation_update_rate.debug_draw", false)
        .Help("Shows the interval of every skeletal mesh that uses update rate optimizations (UE "
              "a.URO.Draw).");

constinit CVar<int32> DebugForceIntervalVar =
    cvar::Var("animation_update_rate.debug_force_interval", 0)
        .Help("Interval of every visible mesh that uses update rate optimizations, in ticks; 0 is "
              "off (UE a.URO.ForceAnimRate).")
        .Range(0, PoseUpdateRateParameters::MaxInterval)
        .Cheat();

constinit CVar<bool> DebugForceInterpolationVar =
    cvar::Var("animation_update_rate.debug_force_interpolation", false)
        .Help("Interpolates long intervals too (UE a.URO.ForceInterpolation).")
        .Cheat();

bool IsEnabled() noexcept {
    return CanReadSettings() ? EnabledVar.Get() : DefaultEnabled;
}

double VisibilityMargin() noexcept {
    return CanReadSettings() ? VisibilityMarginVar.Get() : DefaultVisibilityMargin;
}

bool Interpolates() noexcept {
    return CanReadSettings() ? InterpolationVar.Get() : DefaultInterpolation;
}

bool Draws() noexcept {
    return CanReadSettings() && DebugDrawVar.Get();
}

int32 ForcedInterval() noexcept {
    return CanReadSettings() ? DebugForceIntervalVar.Get() : 0;
}

bool ForcesInterpolation() noexcept {
    return CanReadSettings() && DebugForceInterpolationVar.Get();
}

} // namespace pose_update_rate_settings

namespace render_lod_settings {

constinit CVar<int32> ForceLodVar =
    cvar::Var("render.force_lod", DefaultForceLod)
        .Help("Forces static meshes, synced meshes and terrain to this LOD when 0 or greater; -1 "
              "disables (UE r.ForceLOD).");

constinit CVar<float> StaticMeshDistanceScaleVar =
    cvar::Var("render.static_mesh.lod_distance_scale", DefaultStaticMeshDistanceScale)
        .Help("Scale of the distance used to select static mesh LODs; 2 switches at half the "
              "distance (UE r.StaticMeshLODDistanceScale).");

constinit CVar<float> SkeletalMeshRadiusScaleVar =
    cvar::Var("render.skeletal_mesh.lod_radius_scale", DefaultSkeletalMeshRadiusScale)
        .Help("Scale of the screen radius used to select skeletal mesh LODs, 0.25 to 1 (UE "
              "r.SkeletalMeshLODRadiusScale).");

constinit CVar<float> IndirectMeshTargetScreenSizeVar =
    cvar::Var("render.radia.surface_cache.mesh_target_screen_size",
              DefaultIndirectMeshTargetScreenSize)
        .Help("Indirect lighting draws the coarsest mesh LOD whose screen size is at least this "
              "value (UE r.LumenScene.SurfaceCache.MeshTargetScreenSize).");

int32 ForcedLod() noexcept {
    const int32 value = CanReadSettings() ? ForceLodVar.Get() : DefaultForceLod;
    return value < 0 ? DefaultForceLod : value;
}

float StaticMeshDistanceScale() noexcept {
    return CanReadSettings() ? StaticMeshDistanceScaleVar.Get() : DefaultStaticMeshDistanceScale;
}

float SkeletalMeshRadiusScale() noexcept {
    return CanReadSettings() ? SkeletalMeshRadiusScaleVar.Get() : DefaultSkeletalMeshRadiusScale;
}

float IndirectMeshTargetScreenSize() noexcept {
    return CanReadSettings() ? IndirectMeshTargetScreenSizeVar.Get()
                             : DefaultIndirectMeshTargetScreenSize;
}

} // namespace render_lod_settings

namespace shadow_settings {

constinit CVar<bool> ForceSingleSampleStationaryVar =
    cvar::Var("render.shadow.force_single_sample_stationary", DefaultForceSingleSampleStationary)
        .Help("Objects without a lightmap read the baked shadow of the first stationary "
              "directional light from one volume lightmap sample instead of a per-object shadow "
              "map (UE r.Shadow.ForceSingleSampleShadowingFromStationary).");

} // namespace shadow_settings

#if ROCKS_WITH_EDITOR_DATA

namespace lightmap_preview_settings {

constinit CVar<int32> MaximumMebibytesVar =
    cvar::Var("render.lightmap_preview.max_mib", DefaultMaximumMebibytes)
        .Help("Largest size in MiB of the lightmaps shown while a bake is running, in system "
              "memory and again in video memory; a larger bake runs without the preview.")
        .Range(1, 65536);

constinit CVar<int32> UploadKibibytesVar =
    cvar::Var("render.lightmap_preview.upload_kib", DefaultUploadKibibytes)
        .Help("KiB of preview lightmaps uploaded to textures per frame while a bake is running.")
        .Range(64, 1048576);

uint64 UploadBytes() noexcept {
    const int32 value = CanReadSettings() ? UploadKibibytesVar.Get() : DefaultUploadKibibytes;
    return static_cast<uint64>(value) << 10;
}

} // namespace lightmap_preview_settings

uint64 MaximumLightmapPreviewBytes() noexcept {
    using namespace lightmap_preview_settings;
    const int32 value = CanReadSettings() ? MaximumMebibytesVar.Get() : DefaultMaximumMebibytes;
    return static_cast<uint64>(value) << 20;
}

#endif

namespace sparse_volume_streaming_settings {

constinit CVar<float> RequestMipBiasVar =
    cvar::Var("render.sparse_volume_texture.streaming.request_mip_bias", DefaultRequestMipBias)
        .Help("Bias added to the mip level that volumes request from sparse volume texture "
              "streaming (UE r.SparseVolumeTexture.Streaming.RequestMipBias).");

} // namespace sparse_volume_streaming_settings

namespace skeletal_mesh_cloth_settings {

constinit CVar<bool> ClothEnabledVar =
    cvar::Var("physics.cloth.enabled", DefaultClothEnabled)
        .Help("Enables skeletal mesh cloth simulation; false keeps cloth on the skinned pose (UE "
              "p.ClothPhysics).");

constinit CVar<int32> LodThresholdVar =
    cvar::Var("physics.cloth.lod_threshold", DefaultLodThreshold)
        .Help("Highest predicted LOD that simulates cloth; -1 simulates every LOD (UE "
              "p.ClothPhysics.LODThreshold).");

constinit CVar<bool> UseWorkerThreadVar =
    cvar::Var("physics.cloth.use_worker_thread", DefaultUseWorkerThread)
        .Help("Runs the cloth step on a worker task; false steps on the game thread (UE "
              "p.ClothPhysics.UseTaskThread).");

constinit CVar<bool> WaitForTaskVar =
    cvar::Var("physics.cloth.wait_for_task", DefaultWaitForTask)
        .Help("Joins the cloth task within the post-physics tick instead of before rendering (UE "
              "p.ClothPhysics.WaitForParallelClothTask).");

constinit CVar<bool> TransformTeleportVar =
    cvar::Var("physics.cloth.transform_teleport", DefaultTransformTeleport)
        .Help("Teleports cloth when the component transform is set with teleport (UE "
              "p.ClothPhysics.OnUpdateTransformTeleport).");

constinit CVar<bool> TeleportOverrideVar =
    cvar::Var("physics.cloth.teleport_override", DefaultTeleportOverride)
        .Help("Uses the cloth teleport CVars instead of the component thresholds (UE "
              "p.Cloth.TeleportOverride).");

constinit CVar<bool> ResetAfterTeleportVar =
    cvar::Var("physics.cloth.reset_after_teleport", DefaultResetAfterTeleport)
        .Help("With the teleport override, resets cloth after a detected teleport (UE "
              "p.Cloth.ResetAfterTeleport).");

constinit CVar<float> TeleportDistanceThresholdVar =
    cvar::Var("physics.cloth.teleport_distance_threshold", DefaultTeleportDistanceThreshold)
        .Help("With the teleport override, root bone travel in cm that counts as a teleport; 0 or "
              "less disables (UE p.Cloth.TeleportDistanceThreshold).");

constinit CVar<float> TeleportRotationThresholdVar =
    cvar::Var("physics.cloth.teleport_rotation_threshold", DefaultTeleportRotationThreshold)
        .Help("With the teleport override, root bone rotation in degrees that counts as a teleport "
              "(UE p.Cloth.TeleportRotationThreshold).");

constinit CVar<float> MaxDeltaTimeTeleportMultiplierVar =
    cvar::Var("physics.cloth.max_delta_time_teleport_multiplier",
              DefaultMaxDeltaTimeTeleportMultiplier)
        .Help("A frame longer than this multiple of the maximum physics delta time teleports cloth "
              "(UE p.Cloth.MaxDeltaTimeTeleportMultiplier).");

constinit CVar<float> MaxVelocityScaleVar =
    cvar::Var("physics.cloth.max_velocity_scale", DefaultMaxVelocityScale)
        .Help("Upper bound of the cloth inertia scale; 0 removes inertia (UE "
              "p.Cloth.MaxVelocityScale).");

constinit CVar<bool> DisableTimeDependentIterationsVar =
    cvar::Var("physics.cloth.disable_time_dependent_iterations",
              DefaultDisableTimeDependentIterations)
        .Help("Uses the configured cloth iteration count regardless of frame time (UE "
              "p.ChaosCloth.Solver.DisableTimeDependentNumIterations).");

constinit CVar<float> GravityMultiplierVar =
    cvar::Var("physics.cloth.gravity_multiplier", DefaultGravityMultiplier)
        .Help("Multiplies the gravity applied to cloth (UE p.ChaosCloth.GravityMultiplier).");

constinit CVar<float> MaxVelocityVar =
    cvar::Var("physics.cloth.max_velocity", DefaultMaxVelocity)
        .Help("Upper bound of cloth particle speed relative to the skinned pose in cm/s; 0 "
              "disables (UE p.ChaosCloth.Solver.MaxVelocity).");

constinit CVar<bool> LegacyDisablesAccurateWindVar =
    cvar::Var("physics.cloth.legacy_disables_accurate_wind", DefaultLegacyDisablesAccurateWind)
        .Help("Point-based wind cloth skips the velocity field aerodynamics (UE "
              "p.ChaosCloth.LegacyDisablesAccurateWind).");

constinit CVar<float> TriangleIntersectionMaxDeltaVar =
    cvar::Var("physics.cloth.triangle_intersection_max_delta", DefaultTriangleIntersectionMaxDelta)
        .Help("Largest particle move of one cloth self intersection pass (UE "
              "p.Chaos.TriangleIntersections.MaxDelta).");

constinit CVar<bool> TimeStepSmoothingVar =
    cvar::Var("physics.cloth.time_step_smoothing", DefaultTimeStepSmoothing)
        .Help("Smooths the cloth solver delta time (UE p.ChaosCloth.UseTimeStepSmoothing).");

constinit CVar<float> GlobalMaxLinearVelocityVar =
    cvar::Var("physics.cloth.global_max_linear_velocity", DefaultGlobalMaxLinearVelocity)
        .Help("Global upper bound of the cloth reference linear velocity; 0 disables (UE "
              "p.ChaosCloth.MaxLinearVelocity).");

constinit CVar<float> GlobalMaxLinearAccelerationVar =
    cvar::Var("physics.cloth.global_max_linear_acceleration", DefaultGlobalMaxLinearAcceleration)
        .Help("Global upper bound of the cloth reference linear acceleration; 0 disables (UE "
              "p.ChaosCloth.MaxLinearAcceleration).");

constinit CVar<float> GlobalMaxAngularVelocityVar =
    cvar::Var("physics.cloth.global_max_angular_velocity", DefaultGlobalMaxAngularVelocity)
        .Help("Global upper bound of the cloth reference angular velocity; 0 disables (UE "
              "p.ChaosCloth.MaxAngularVelocity).");

constinit CVar<float> GlobalMaxAngularAccelerationVar =
    cvar::Var("physics.cloth.global_max_angular_acceleration", DefaultGlobalMaxAngularAcceleration)
        .Help("Global upper bound of the cloth reference angular acceleration; 0 disables (UE "
              "p.ChaosCloth.MaxAngularAcceleration).");

constinit CVar<float> EnvironmentPaddingVar =
    cvar::Var("physics.cloth.environment_padding", ClothEnvironmentDefaultPadding)
        .Help("Padding in cm added to the cloth component bounds when querying environment "
              "collisions (UE [ClothSettings] EnvironmentCollisionPadding).");

constinit CVar<float> EnvironmentThicknessVar =
    cvar::Var("physics.cloth.environment_thickness", ClothEnvironmentDefaultThickness)
        .Help("Thickness in cm added to environment boxes and convex planes for cloth (UE "
              "[ClothSettings] EnvironmentCollisionThickness).");

constinit CVar<int32> EnvironmentMaxShapesVar =
    cvar::Var("physics.cloth.environment_max_shapes", ClothEnvironmentDefaultMaxShapes)
        .Help("Maximum shape count of one environment body used for cloth collision (UE "
              "[ClothSettings] EnvironmentCollisionMaxShapes).");

} // namespace skeletal_mesh_cloth_settings

namespace ragdoll_settings {

constinit CVar<bool> RagdollEnabledVar =
    cvar::Var("physics.ragdoll.enabled", DefaultRagdollEnabled)
        .Help("Creates every physics asset body of skeletal meshes; false creates only the root "
              "body. Read when the physics state is created (UE p.RagdollPhysics).");

} // namespace ragdoll_settings

namespace post_process_default_settings {

constinit CVar<bool> BloomVar =
    cvar::Var("render.default.bloom", true)
        .Help("Project default of bloom; false sets its intensity to 0, volumes, cameras and "
              "camera modifiers still override it (UE r.DefaultFeature.Bloom).");

constinit CVar<bool> AmbientOcclusionVar =
    cvar::Var("render.default.ambient_occlusion", true)
        .Help(
            "Project default of ambient occlusion; false sets its intensity to 0, volumes, cameras "
            "and camera modifiers still override it (UE r.DefaultFeature.AmbientOcclusion).");

constinit CVar<bool> AutoExposureVar =
    cvar::Var("render.default.auto_exposure", true)
        .Help("Project default of auto exposure; false fixes the exposure by giving the same "
              "minimum and maximum brightness, volumes, cameras and camera modifiers still "
              "override it (UE r.DefaultFeature.AutoExposure).");

constinit CVar<int32> AutoExposureMethodVar =
    cvar::Var("render.default.auto_exposure.method", 0)
        .Help("Project default auto exposure method: 0 histogram, 1 basic, 2 manual; volumes, "
              "cameras and camera modifiers still override it (UE "
              "r.DefaultFeature.AutoExposure.Method).")
        .Range(0, 2);

constinit CVar<float> AutoExposureBiasVar =
    cvar::Var("render.default.auto_exposure.bias", 1.0f)
        .Help("Project default exposure compensation in stops; volumes, cameras and camera "
              "modifiers still override it (UE r.DefaultFeature.AutoExposure.Bias).");

constinit CVar<bool> MotionBlurVar =
    cvar::Var("render.default.motion_blur", true)
        .Help("Project default of motion blur; false sets its amount to 0, volumes, cameras and "
              "camera modifiers still override it (UE r.DefaultFeature.MotionBlur).");

constinit CVar<bool> LensFlareVar =
    cvar::Var("render.default.lens_flare", false)
        .Help("Project default of lens flares; false sets their intensity to 0, volumes, cameras "
              "and camera modifiers still override it (UE r.DefaultFeature.LensFlare).");

constinit CVar<float> LocalExposureHighlightContrastVar =
    cvar::Var("render.default.local_exposure.highlight_contrast", 1.0f)
        .Help("Project default highlight contrast scale of local exposure, clamped to 0..1; "
              "volumes, cameras and camera modifiers still override it (UE "
              "r.DefaultFeature.LocalExposure.HighlightContrastScale).");

constinit CVar<float> LocalExposureShadowContrastVar =
    cvar::Var("render.default.local_exposure.shadow_contrast", 1.0f)
        .Help("Project default shadow contrast scale of local exposure, clamped to 0..1; volumes, "
              "cameras and camera modifiers still override it (UE "
              "r.DefaultFeature.LocalExposure.ShadowContrastScale).");

} // namespace post_process_default_settings

Result<void> RegisterWorldIntegrationSettings(config::ConfigContext& context) noexcept {
    if (auto registered = detail::RegisterIdleMovableCommands(context); !registered) {
        return registered;
    }

    if (auto region = context.RegisterConsoleRegion("animation_update_rate");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto registered = context.Register(lightmap_preview_settings::MaximumMebibytesVar,
                                           lightmap_preview_settings::UploadKibibytesVar);
        !registered) {
        return registered;
    }
#endif

    return context.Register(
        skinned_mesh_settings::LodBiasVar, skinned_mesh_settings::MorphTargetMaxBlendWeightVar,
        pose_update_rate_settings::EnabledVar, pose_update_rate_settings::VisibilityMarginVar,
        pose_update_rate_settings::InterpolationVar, pose_update_rate_settings::DebugDrawVar,
        pose_update_rate_settings::DebugForceIntervalVar,
        pose_update_rate_settings::DebugForceInterpolationVar, render_lod_settings::ForceLodVar,
        render_lod_settings::StaticMeshDistanceScaleVar,
        render_lod_settings::SkeletalMeshRadiusScaleVar,
        render_lod_settings::IndirectMeshTargetScreenSizeVar,
        shadow_settings::ForceSingleSampleStationaryVar,
        sparse_volume_streaming_settings::RequestMipBiasVar, ragdoll_settings::RagdollEnabledVar,
        skeletal_mesh_cloth_settings::ClothEnabledVar,
        skeletal_mesh_cloth_settings::LodThresholdVar,
        skeletal_mesh_cloth_settings::UseWorkerThreadVar,
        skeletal_mesh_cloth_settings::WaitForTaskVar,
        skeletal_mesh_cloth_settings::TransformTeleportVar,
        skeletal_mesh_cloth_settings::TeleportOverrideVar,
        skeletal_mesh_cloth_settings::ResetAfterTeleportVar,
        skeletal_mesh_cloth_settings::TeleportDistanceThresholdVar,
        skeletal_mesh_cloth_settings::TeleportRotationThresholdVar,
        skeletal_mesh_cloth_settings::MaxDeltaTimeTeleportMultiplierVar,
        skeletal_mesh_cloth_settings::MaxVelocityScaleVar,
        skeletal_mesh_cloth_settings::DisableTimeDependentIterationsVar,
        skeletal_mesh_cloth_settings::GravityMultiplierVar,
        skeletal_mesh_cloth_settings::MaxVelocityVar,
        skeletal_mesh_cloth_settings::LegacyDisablesAccurateWindVar,
        skeletal_mesh_cloth_settings::TriangleIntersectionMaxDeltaVar,
        skeletal_mesh_cloth_settings::TimeStepSmoothingVar,
        skeletal_mesh_cloth_settings::GlobalMaxLinearVelocityVar,
        skeletal_mesh_cloth_settings::GlobalMaxLinearAccelerationVar,
        skeletal_mesh_cloth_settings::GlobalMaxAngularVelocityVar,
        skeletal_mesh_cloth_settings::GlobalMaxAngularAccelerationVar,
        skeletal_mesh_cloth_settings::EnvironmentPaddingVar,
        skeletal_mesh_cloth_settings::EnvironmentThicknessVar,
        skeletal_mesh_cloth_settings::EnvironmentMaxShapesVar,
        post_process_default_settings::BloomVar, post_process_default_settings::AmbientOcclusionVar,
        post_process_default_settings::AutoExposureVar,
        post_process_default_settings::AutoExposureMethodVar,
        post_process_default_settings::AutoExposureBiasVar,
        post_process_default_settings::MotionBlurVar, post_process_default_settings::LensFlareVar,
        post_process_default_settings::LocalExposureHighlightContrastVar,
        post_process_default_settings::LocalExposureShadowContrastVar);
}

} // namespace rocks
