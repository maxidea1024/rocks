#include "VirtualShadowCVars.h"

#include <Config/CVar.h>
#include <Renderer/VirtualShadowSettings.h>

// 가상 그림자의 설정이다(Docs/Design/VirtualShadows 7.3절 — UE r.Shadow.Virtual.*). 범위 밖 대입은
// 거부한다.
namespace rocks::render {

namespace virtual_shadow_cvars_detail {

constexpr VirtualShadowSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.virtual_shadows.enabled", Defaults.enabled)
        .Help("Give shadow memory only to the parts of a very large shadow map that the screen "
              "reads, in views with deferred lighting. Needs D3D12 or Vulkan; other devices keep "
              "the shadow atlas (UE r.Shadow.Virtual.Enable).");

constinit CVar<bool> CacheVar =
    cvar::Var("render.virtual_shadows.cache", Defaults.cache)
        .Help("Reuse the shadow pages that nothing changed. Off draws every page again each "
              "frame, which tells whether a wrong shadow comes from the cache (UE "
              "r.Shadow.Virtual.Cache).");

constinit CVar<bool> OcclusionVar =
    cvar::Var("render.virtual_shadows.occlusion", Defaults.occlusion)
        .Help("Skip the objects that nearer Polyte meshes hide completely from the light. The "
              "shadows stay the same (UE r.Shadow.Virtual.UseHZB).");

constinit CVar<bool> InvalidateOnLodDeltaVar =
    cvar::Var("render.virtual_shadows.invalidate_on_lod_delta", Defaults.invalidateOnLodDelta)
        .Help("Draw a shadow page again when finer Polyte geometry for it has streamed in. Off "
              "keeps the coarser shadow until something else redraws the page, which costs much "
              "less while the camera moves (UE r.Nanite.VSMInvalidateOnLODDelta).");

constinit CVar<int32> MaxPagesVar =
    cvar::Var("render.virtual_shadows.max_pages", static_cast<int32>(Defaults.maxPages))
        .Help("Pages of 128 x 128 texels in the shadow pool. A page takes 128 KiB. Shadows get "
              "coarser when the pool is full (UE r.Shadow.Virtual.MaxPhysicalPages).")
        .Range(static_cast<int32>(VirtualShadowMinPages),
               static_cast<int32>(VirtualShadowMaxPages));

constinit CVar<int32> MaxPageAgeVar =
    cvar::Var("render.virtual_shadows.max_page_age", static_cast<int32>(Defaults.maxPageAge))
        .Help("Frames that a page stays in the pool after the screen stopped reading it (UE "
              "r.Shadow.Virtual.Cache.MaxPageAgeSinceLastRequest).")
        .Range(1, static_cast<int32>(VirtualShadowMaxPageAge));

constinit CVar<int32> MaxSmallLightUpdatesVar =
    cvar::Var("render.virtual_shadows.max_small_light_updates",
              static_cast<int32>(Defaults.maxSmallLightUpdates))
        .Help(
            "Point, spot and rect lights that are tiny on screen do not redraw their shadows when "
            "objects move near them. This many of them catch up each frame, the longest waiting "
            "first (UE r.Shadow.Virtual.MaxDistantUpdatePerFrame).")
        .Range(0, static_cast<int32>(VirtualShadowMaxSmallLightUpdates));

constinit CVar<int32> FirstLevelVar =
    cvar::Var("render.virtual_shadows.clipmap.first_level", Defaults.firstClipmapLevel)
        .Help("Finest clipmap level of a directional light. Level L covers 2^(L+1) cm around the "
              "camera (UE r.Shadow.Virtual.Clipmap.FirstLevel).")
        .Range(0, VirtualShadowMaxClipmapLevel);

constinit CVar<int32> LastLevelVar =
    cvar::Var("render.virtual_shadows.clipmap.last_level", Defaults.lastClipmapLevel)
        .Help("Coarsest clipmap level of a directional light. There are no shadows beyond its "
              "range. A value below the first level uses the first level (UE "
              "r.Shadow.Virtual.Clipmap.LastLevel).")
        .Range(0, VirtualShadowMaxClipmapLevel);

constinit CVar<int32> WorldOffsetLodBiasVar =
    cvar::Var("render.virtual_shadows.clipmap.world_offset_lod_bias", Defaults.worldOffsetLodBias)
        .Help("How many clipmap levels beyond its world position offset disable distance an object "
              "keeps moving in directional shadows. Each level less halves that range, and the "
              "shadows outside it stay cached. Low sun angles need 2 to 4 (UE "
              "r.Shadow.Virtual.Clipmap.WPODisableDistance.LodBias).")
        .Range(0, VirtualShadowMaxWorldOffsetLodBias);

constinit CVar<float> DirectionalBiasVar =
    cvar::Var("render.virtual_shadows.resolution_bias.directional", Defaults.directionalBias.still)
        .Help("Levels added to the shadow resolution of directional lights. 1 halves it and -1 "
              "doubles it (UE r.Shadow.Virtual.ResolutionLodBiasDirectional).")
        .Range(-VirtualShadowMaxResolutionBias, VirtualShadowMaxResolutionBias);

constinit CVar<float> DirectionalMovingBiasVar =
    cvar::Var("render.virtual_shadows.resolution_bias.directional_moving",
              Defaults.directionalBias.moving)
        .Help("The same for directional lights that are moving (UE "
              "r.Shadow.Virtual.ResolutionLodBiasDirectionalMoving).")
        .Range(-VirtualShadowMaxResolutionBias, VirtualShadowMaxResolutionBias);

constinit CVar<float> LocalBiasVar =
    cvar::Var("render.virtual_shadows.resolution_bias.local", Defaults.localBias.still)
        .Help("Levels added to the shadow resolution of point, spot and rect lights. 1 halves it "
              "and -1 doubles it (UE r.Shadow.Virtual.ResolutionLodBiasLocal).")
        .Range(-VirtualShadowMaxResolutionBias, VirtualShadowMaxResolutionBias);

constinit CVar<float> LocalMovingBiasVar =
    cvar::Var("render.virtual_shadows.resolution_bias.local_moving", Defaults.localBias.moving)
        .Help("The same for point, spot and rect lights that are moving (UE "
              "r.Shadow.Virtual.ResolutionLodBiasLocalMoving).")
        .Range(-VirtualShadowMaxResolutionBias, VirtualShadowMaxResolutionBias);

constinit CVar<float> NormalBiasVar =
    cvar::Var("render.virtual_shadows.normal_bias", Defaults.normalBias)
        .Help("How far a shadow is read off the surface along its normal. 1 is a thousandth of "
              "the half width of the screen at that distance. Large values lift contact shadows, "
              "small ones let surfaces shadow themselves (UE r.Shadow.Virtual.NormalBias).")
        .Range(0.0f, VirtualShadowMaxNormalBias);

constinit CVar<int32> DirectionalRaysVar =
    cvar::Var("render.virtual_shadows.rays.directional",
              static_cast<int32>(Defaults.directionalRays.rays))
        .Help("Shadow rays per pixel for each directional light. They blur the shadow by the size "
              "of the light. 0 reads the shadow map once, with a hard edge (UE "
              "r.Shadow.Virtual.SMRT.RayCountDirectional).")
        .Range(0, static_cast<int32>(VirtualShadowMaxRays));

constinit CVar<int32> LocalRaysVar =
    cvar::Var("render.virtual_shadows.rays.local", static_cast<int32>(Defaults.localRays.rays))
        .Help("The same for each point, spot and rect light (UE "
              "r.Shadow.Virtual.SMRT.RayCountLocal).")
        .Range(0, static_cast<int32>(VirtualShadowMaxRays));

constinit CVar<int32> DirectionalSamplesVar =
    cvar::Var("render.virtual_shadows.samples.directional",
              static_cast<int32>(Defaults.directionalRays.samples))
        .Help("Shadow map samples along a ray of a directional light. More samples widen the blur "
              "correctly far from the occluder (UE "
              "r.Shadow.Virtual.SMRT.SamplesPerRayDirectional).")
        .Range(1, static_cast<int32>(VirtualShadowMaxRaySamples));

constinit CVar<int32> LocalSamplesVar =
    cvar::Var("render.virtual_shadows.samples.local",
              static_cast<int32>(Defaults.localRays.samples))
        .Help("The same for point, spot and rect lights (UE "
              "r.Shadow.Virtual.SMRT.SamplesPerRayLocal).")
        .Range(1, static_cast<int32>(VirtualShadowMaxRaySamples));

constinit CVar<float> ScreenRayLengthVar =
    cvar::Var("render.virtual_shadows.screen_ray_length", Defaults.screenRayLength)
        .Help("How far a shadow ray first follows the depth buffer, as a part of half the screen "
              "height. It skips the gap between the visible surface and the coarser one in the "
              "shadow map. 0 turns it off (UE r.Shadow.Virtual.ScreenRayLength).")
        .Range(0.0f, VirtualShadowMaxScreenRayLength);

} // namespace virtual_shadow_cvars_detail

Result<void> RegisterVirtualShadowCVars(config::ConfigContext& context) noexcept {
    namespace cvars = virtual_shadow_cvars_detail;
    return context.Register(
        cvars::EnabledVar, cvars::CacheVar, cvars::OcclusionVar, cvars::InvalidateOnLodDeltaVar,
        cvars::MaxPagesVar, cvars::MaxPageAgeVar, cvars::MaxSmallLightUpdatesVar,
        cvars::FirstLevelVar, cvars::LastLevelVar, cvars::WorldOffsetLodBiasVar,
        cvars::DirectionalBiasVar, cvars::DirectionalMovingBiasVar, cvars::LocalBiasVar,
        cvars::LocalMovingBiasVar, cvars::NormalBiasVar, cvars::DirectionalRaysVar,
        cvars::LocalRaysVar, cvars::DirectionalSamplesVar, cvars::LocalSamplesVar,
        cvars::ScreenRayLengthVar);
}

VirtualShadowSettings VirtualShadowSettingsFromCVars() noexcept {
    namespace cvars = virtual_shadow_cvars_detail;
    VirtualShadowSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.cache = cvars::CacheVar.Get();
    settings.occlusion = cvars::OcclusionVar.Get();
    settings.invalidateOnLodDelta = cvars::InvalidateOnLodDeltaVar.Get();
    settings.maxPages = static_cast<uint32>(cvars::MaxPagesVar.Get());
    settings.maxPageAge = static_cast<uint32>(cvars::MaxPageAgeVar.Get());
    settings.maxSmallLightUpdates = static_cast<uint32>(cvars::MaxSmallLightUpdatesVar.Get());
    settings.firstClipmapLevel = cvars::FirstLevelVar.Get();
    settings.lastClipmapLevel = cvars::LastLevelVar.Get();
    settings.worldOffsetLodBias = cvars::WorldOffsetLodBiasVar.Get();
    settings.directionalBias = {cvars::DirectionalBiasVar.Get(),
                                cvars::DirectionalMovingBiasVar.Get()};
    settings.localBias = {cvars::LocalBiasVar.Get(), cvars::LocalMovingBiasVar.Get()};
    settings.normalBias = cvars::NormalBiasVar.Get();
    settings.directionalRays = {static_cast<uint32>(cvars::DirectionalRaysVar.Get()),
                                static_cast<uint32>(cvars::DirectionalSamplesVar.Get())};
    settings.localRays = {static_cast<uint32>(cvars::LocalRaysVar.Get()),
                          static_cast<uint32>(cvars::LocalSamplesVar.Get())};
    settings.screenRayLength = cvars::ScreenRayLengthVar.Get();
    return settings;
}

} // namespace rocks::render
