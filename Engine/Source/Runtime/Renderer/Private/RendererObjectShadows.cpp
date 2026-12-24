#include "ShadowCandidate.h"

#include <RenderData/SceneChangeList.h>
#include <Renderer/Renderer.h>
#include <Renderer/SceneVisibility.h>
#include <Renderer/TranslucentShadows.h>

// directional 광원의 물체별 그림자(Docs/Design/Renderer 53.3절)와, 구운 그림자 mask를 쓰는 광원의
// 정적 그림자를 mask 없는 화소가 받는 길이다(30.6.6절 RS7e2c).
namespace rocks::render {

namespace renderer_object_shadows_cpp {

namespace {

// 자기 그림자 view를 따로 달라고 한 물체인가다(UE bCastInsetShadow·bSelfShadowOnly).
bool WantsOwnShadow(uint32 flags) noexcept {
    return (flags & (RenderInstanceCastInsetShadow | RenderInstanceSelfShadowOnly)) != 0;
}

// Stationary directional이 구운 그림자가 없는 물체마다 그림자를 만드는가다(UE
// DirectionalLightComponent.cpp:446–454).
bool UsesStationaryObjectShadows(const RenderLightDesc& light, const LightShadowRule& rule,
                                 const ShadowSettings& settings) noexcept {
    return rule.usesMask && rule.isDynamic && light.insetShadowsForMovableObjects &&
           rule.distance < static_cast<double>(settings.objectMaxStationaryDistance);
}

// 불투명 base pass로만 그려서 구운 mask를 읽는 인스턴스인가다.
bool ReadsMaskEverywhere(const RenderScene& scene, uint32 row) noexcept {
    if (!scene.HasLightmap(row)) {
        return false;
    }

    for (const DrawItemKey& item : scene.DrawItems(row)) {
        if (item.pass == MeshPass::Translucent || item.pass == MeshPass::SingleLayerWater) {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace renderer_object_shadows_cpp

Result<void> Renderer::AddObjectShadows(const RenderScene& scene, usize firstView, usize viewCount,
                                        uint32 lightRow) noexcept {
    using namespace renderer_object_shadows_cpp;
    const RenderLightDesc& sun = scene.Lights().Desc(lightRow);
    const Span<const RenderViewResult> views = Views().Slice(firstView, viewCount);
    const UnbuiltCasterRule unbuilt =
        ResolveLightShadowRule(sun, shadowSettings_.unbuilt, true).unbuiltCasters;
    // 구운 mask를 읽는 view의 규칙은 같다. 거리 fade는 광원이 정한다.
    const RenderViewResult* maskedView = nullptr;
    ShadowDistanceFade fade;
    for (const RenderViewResult& view : views) {
        const LightShadowRule rule =
            ResolveLightShadowRule(sun, shadowSettings_.unbuilt, view.readsStaticShadows);
        if (UsesStationaryObjectShadows(sun, rule, shadowSettings_)) {
            maskedView = &view;
            fade = ComputeShadowDistanceFade(ApplyLightShadowRule(sun, rule), shadowSettings_);
        }
    }

    Array<ShadowCandidate> objects(*allocator_);
    for (uint32 row = 0; row < scene.RowCount(); ++row) {
        if (!scene.IsRowAlive(row) || (scene.Flags(row) & RenderInstanceCastShadow) == 0) {
            continue;
        }

        const uint32 flags = scene.Flags(row);
        const bool isStationaryObject =
            maskedView != nullptr && CanCastShadow(flags, ShadowCasterSet::Unbaked, unbuilt);
        if (!isStationaryObject &&
            !(WantsOwnShadow(flags) && CanCastShadow(flags, ShadowCasterSet::All, unbuilt))) {
            continue;
        }

        const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
        if (!ShadowCasterInDrawDistance(bounds.origin, scene.DrawDistance(row), views)) {
            continue;
        }

        double radius = 0.0;
        for (const RenderViewResult& view : views) {
            radius = math::Max(radius, TranslucentShadowScreenRadius(view.view, bounds.origin,
                                                                     bounds.sphereRadius));
        }

        if (auto pushed = objects.TryPushBack(ShadowCandidate{row, radius}); !pushed) {
            return pushed;
        }
    }

    // 화면에서 큰 것부터 상한까지다.
    objects.Sort(IsLargerShadowCandidate);
    const bool isScreenGroup = shadows_.groups.IsEmpty();
    uint32 made = 0;
    for (const ShadowCandidate& object : objects) {
        const LocalShadowResolution resolution = ComputeObjectShadowResolution(
            object.screenRadius, sun.shadowResolutionScale, shadowSettings_);
        if (resolution.innerResolution == 0) {
            continue;
        }

        if (made >= shadowSettings_.maxObjects) {
            shadows_.droppedObjects += isScreenGroup ? 1u : 0u;
            continue;
        }

        const uint32 flags = scene.Flags(object.row);
        const BoxSphereBounds<double>& bounds = scene.WorldBounds(object.row);
        const uint32 number = made++;
        ShadowViewSetup setup = MakeObjectShadow(
            sun, lightRow, number, object.row, bounds.origin, bounds.sphereRadius, resolution,
            (flags & RenderInstanceSelfShadowOnly) != 0, shadowSettings_);
        setup.forMaskedViews = !WantsOwnShadow(flags);
        if (auto pushed = PushShadowView(setup, firstView); !pushed) {
            return pushed;
        }

        // 물체가 받는 정적 그림자(UE preshadow)다. CSM 안에서는 정적 물체가 CSM에 있다.
        bool needsPreshadow = false;
        for (const RenderViewResult& view : views) {
            needsPreshadow =
                needsPreshadow ||
                (maskedView != nullptr && view.readsStaticShadows &&
                 (flags & RenderInstanceBakedOccluder) == 0 &&
                 IsInstanceVisible(bounds, flags, scene.DrawDistance(object.row), view.view) &&
                 NeedsPreshadow(view.view, fade, bounds.origin, bounds.sphereRadius));
        }

        const LocalShadowResolution received = ComputeObjectShadowResolution(
            object.screenRadius, sun.shadowResolutionScale, shadowSettings_,
            shadowSettings_.objectPreshadowResolutionFactor);
        if (!needsPreshadow || received.innerResolution == 0) {
            continue;
        }

        ShadowViewSetup preshadow =
            MakeObjectShadow(sun, lightRow, number, object.row, bounds.origin, bounds.sphereRadius,
                             received, false, shadowSettings_);
        preshadow.casters = ShadowCasterSet::Baked;
        preshadow.forMaskedViews = true;
        if (auto pushed = PushShadowView(preshadow, firstView); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool Renderer::HasUnmaskedReceiver(const RenderScene& scene, const RenderLightDesc& light,
                                   Span<const RenderViewResult> views) const noexcept {
    using namespace renderer_object_shadows_cpp;
    // 지형은 아직 구운 그림자를 읽지 않는다(RS7e5).
    if (scene.Terrains().LiveCount() > 0) {
        return true;
    }

    for (const RenderViewResult& view : views) {
        const bool fogReceives = view.volumetricFog.enabled && light.castVolumetricShadow;
        const bool voxelsReceive =
            ResolveIndirectLightingMethods(view.view.post, indirectLightingCaps_).gi ==
            DynamicGiMethod::VoxelConeTracing;
        if (fogReceives || voxelsReceive || !view.heterogeneousVolumes.volumes.IsEmpty()) {
            return true;
        }
    }

    for (uint32 row = 0; row < scene.RowCount(); ++row) {
        if (!scene.IsRowAlive(row) || (scene.Flags(row) & RenderInstanceVisible) == 0 ||
            ReadsMaskEverywhere(scene, row)) {
            continue;
        }

        const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
        const double reach = light.attenuationRadius + bounds.sphereRadius;
        const Vec3d offset = bounds.origin - light.position;
        if (Dot(offset, offset) <= reach * reach) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::render
