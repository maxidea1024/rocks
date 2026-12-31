#include "ShadowCandidate.h"
#include "UnmaskedReceivers.h"

#include <Core/Math/IntersectionOverlap.h>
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

// 구운 mask를 화소마다 읽는 인스턴스인가다. 반투명 section이 있으면 라이트맵이 있어도 아니다:
// 반투명 조명 볼륨과 PerVertex 정점은 mask가 아니라 local 광원의 정적 타일을 읽는다(30.7.10절).
bool ReadsMaskEverywhere(const RenderScene& scene, uint32 row) noexcept {
    for (const DrawItemKey& item : scene.DrawItems(row)) {
        if (item.pass == MeshPass::Translucent) {
            return false;
        }
    }

    return scene.HasLightmap(row);
}

// 이 directional의 정적 그림자를 볼륨 라이트맵에서 한 점으로 읽는 인스턴스인가다(30.6.10절 RS7e4c —
// UE ShadowSetup.cpp:3604). 볼륨에는 채널 0의 가림만 있다. 물도 볼륨을 읽고, 반투명은 물체 그림자를
// 받지 않는다. 구운 mask를 읽는 view에서만 뜻이 있다.
bool ReadsSingleSampleShadow(const RenderScene& scene, uint32 row,
                             const RenderLightDesc& sun) noexcept {
    return sun.shadowMapChannel == 0 && scene.VolumeLightmaps().IsEnabled() &&
           (scene.Flags(row) & RenderInstanceSingleSampleStationaryShadow) != 0 &&
           !scene.HasLightmap(row);
}

// 물체와 그 그림자가 지나는 부피가 view 하나에라도 보일 수 있는가다. 구를 빛 방향으로 받는
// 거리만큼 민 capsule이다.
bool MayShowObjectShadow(const RenderLightDesc& sun, const Vec3d& center, double radius,
                         const ShadowSettings& settings,
                         Span<const RenderViewResult> views) noexcept {
    // 받는 거리는 물체의 앞끝에서 잰다. direction은 광원 쪽이다.
    const Vec3d end =
        center -
        sun.direction * math::Max(ObjectShadowCastDistance(radius, settings) - radius, 0.0);
    for (const RenderViewResult& view : views) {
        const Vec3d& camera = view.view.cameraLocation;
        const Capsule<double> swept(center - camera, end - camera, radius);
        if (Overlap(view.view.frustum, swept) == QueryResult::Hit) {
            return true;
        }
    }

    return false;
}

// 큰 것부터 limit개만 남기며 넣는다. 밀려난 후보 수를 dropped에 더한다.
Result<void> KeepLargest(Array<ShadowCandidate>& kept, const ShadowCandidate& candidate,
                         usize limit, uint32& dropped) noexcept {
    if (kept.Size() >= limit) {
        ++dropped;
        if (limit == 0 || !IsLargerShadowCandidate(candidate, kept[limit - 1])) {
            return Result<void>::Success();
        }

        (void)kept.TryPopBack();
    }

    if (auto pushed = kept.TryPushBack(candidate); !pushed) {
        return pushed;
    }

    for (usize at = kept.Size() - 1; at > 0 && IsLargerShadowCandidate(candidate, kept[at - 1]);
         --at) {
        kept[at] = kept[at - 1];
        kept[at - 1] = candidate;
    }

    return Result<void>::Success();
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

    // 모든 화면이 해를 가상 그림자로 읽으면 전용 해상도가 필요 없다. 자기에게만 드리우는 그림자만
    // 만든다(Docs/Design/VirtualShadows 6.5절).
    bool onlySelfShadows = true;
    for (usize index = 0; index < viewCount; ++index) {
        onlySelfShadows =
            onlySelfShadows &&
            virtualShadows_.Reads(firstView + index,
                                  ResolveLightShadowRule(sun, shadowSettings_.unbuilt,
                                                         views[index].readsStaticShadows));
    }

    // 볼륨 라이트맵이 켜져 있고 채널이 0이면 구운 물체는 모두 자기 mask를 읽는다. 아니면 라이트맵이
    // 없는 구운 물체의 화소가 preshadow를 받는다(30.6.6절).
    const bool castersReceive = sun.shadowMapChannel != 0 || !scene.VolumeLightmaps().IsEnabled();
    // CSM이 없는 view(직교, cascade 0)의 물체는 거리와 상관없이 정적 그림자를 따로 받는다.
    const auto hasCascade = [&](usize viewIndex) noexcept {
        for (const ShadowViewSetup& setup : shadows_.views) {
            if (setup.kind == ShadowViewKind::Cascade && setup.viewIndex == viewIndex) {
                return true;
            }
        }

        return false;
    };
    // 물체가 받는 정적 그림자(UE preshadow)의 해상도다. 받지 않으면 0이다. CSM 안에서는 정적 물체가
    // CSM에 있다.
    const auto receivedResolution = [&](uint32 row, double radius) noexcept {
        const uint32 flags = scene.Flags(row);
        if (maskedView == nullptr || (flags & RenderInstanceBakedOccluder) != 0 ||
            ReadsSingleSampleShadow(scene, row, sun)) {
            return LocalShadowResolution{};
        }

        const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
        for (usize index = 0; index < viewCount; ++index) {
            const RenderViewResult& view = views[index];
            if (view.readsStaticShadows &&
                IsInstanceVisible(bounds, flags, scene.DrawDistance(row), view.view) &&
                NeedsPreshadow(view.view,
                               hasCascade(firstView + index) ? fade : ShadowDistanceFade{},
                               bounds.origin, bounds.sphereRadius)) {
                return ComputePreshadowResolution(radius, sun.shadowResolutionScale,
                                                  shadowSettings_);
            }
        }

        return LocalShadowResolution{};
    };

    // 화면에서 큰 것부터 상한까지다. 그림자가 화면에 닿지 않는 물체는 상한을 쓰지 않는다.
    Array<ShadowCandidate> objects(*allocator_);
    uint32 dropped = 0;
    for (uint32 row = 0; row < scene.RowCount(); ++row) {
        // 지형은 물체별 그림자가 없다(지형 16.6절).
        if (!scene.IsRowAlive(row) || (scene.Flags(row) & RenderInstanceCastShadow) == 0 ||
            (scene.Flags(row) & RenderInstancePolyteOnly) != 0 || !scene.HasInstances(row) ||
            (onlySelfShadows && (scene.Flags(row) & RenderInstanceSelfShadowOnly) == 0)) {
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

        // 자기 그림자가 사라질 만큼 작아도 정적 그림자는 받는다.
        const bool hasShadow =
            ComputeObjectShadowResolution(radius, sun.shadowResolutionScale, shadowSettings_)
                    .innerResolution != 0 ||
            receivedResolution(row, radius).innerResolution != 0;
        if (!hasShadow ||
            !MayShowObjectShadow(sun, bounds.origin, bounds.sphereRadius, shadowSettings_, views)) {
            continue;
        }

        if (auto kept = KeepLargest(objects, ShadowCandidate{row, radius},
                                    shadowSettings_.maxObjects, dropped);
            !kept) {
            return kept;
        }
    }

    // 화면 view 묶음만 센다.
    shadows_.droppedObjects += shadows_.groups.IsEmpty() ? dropped : 0u;
    uint32 made = 0;
    for (const ShadowCandidate& object : objects) {
        const LocalShadowResolution resolution = ComputeObjectShadowResolution(
            object.screenRadius, sun.shadowResolutionScale, shadowSettings_);
        const uint32 flags = scene.Flags(object.row);
        const BoxSphereBounds<double>& bounds = scene.WorldBounds(object.row);
        const uint32 number = made++;
        if (resolution.innerResolution != 0) {
            ShadowViewSetup setup = MakeObjectShadow(
                sun, lightRow, number, object.row, bounds.origin, bounds.sphereRadius, resolution,
                (flags & RenderInstanceSelfShadowOnly) != 0, shadowSettings_);
            setup.forMaskedViews = !WantsOwnShadow(flags);
            if (auto pushed = PushShadowView(setup, firstView); !pushed) {
                return pushed;
            }
        }

        const LocalShadowResolution received = receivedResolution(object.row, object.screenRadius);
        if (received.innerResolution == 0) {
            continue;
        }

        const ShadowViewSetup preshadow =
            MakePreshadow(sun, lightRow, number, object.row, bounds.origin, bounds.sphereRadius,
                          received, castersReceive, shadowSettings_);
        if (auto pushed = PushShadowView(preshadow, firstView); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool UnmaskedReceivers::MayReceive(const RenderLightDesc& light) const noexcept {
    if (isEverywhere || (hasVolumetricFog && light.castVolumetricShadow)) {
        return true;
    }

    for (const Vec4d& sphere : spheres) {
        const double reach = light.attenuationRadius + sphere.w;
        const Vec3d offset = sphere.Xyz() - light.position;
        if (Dot(offset, offset) <= reach * reach) {
            return true;
        }
    }

    return false;
}

Result<void> Renderer::CollectUnmaskedReceivers(const RenderScene& scene,
                                                Span<const RenderViewResult> views,
                                                UnmaskedReceivers& receivers) const noexcept {
    using namespace renderer_object_shadows_cpp;
    // 지형은 아직 구운 그림자를 읽지 않는다(RS7e5).
    receivers.isEverywhere = scene.Terrains().LiveCount() > 0;
    for (const RenderViewResult& view : views) {
        const bool voxelsReceive =
            view.view.indirectLighting.gi == DynamicGiMethod::VoxelConeTracing;
        receivers.isEverywhere =
            receivers.isEverywhere || voxelsReceive || !view.heterogeneousVolumes.volumes.IsEmpty();
        receivers.hasVolumetricFog = receivers.hasVolumetricFog || view.volumetricFog.enabled;
    }

    if (receivers.isEverywhere) {
        return Result<void>::Success();
    }

    // 두 view에 보이는 물체는 두 번 들어갈 수 있다. 한 view라도 mask가 아닌 것을 읽으면 들어간다.
    for (const RenderViewResult& view : views) {
        // Polyte로 그리는 행을 뺀 나머지이고 순서가 같다.
        const Span<const uint32> meshRows = view.MeshRows().rows;
        usize nextMeshRow = 0;
        for (const uint32 row : view.visibleRows) {
            const bool isMeshRow = nextMeshRow < meshRows.Size() && meshRows[nextMeshRow] == row;
            nextMeshRow += isMeshRow ? 1 : 0;
            // Polyte로 그리는 section은 반투명이 아니다. 원래 머티리얼은 반투명일 수
            // 있다(Docs/Design/Polyte 12.3.1절).
            const bool readsMask =
                isMeshRow ? ReadsMaskEverywhere(scene, row) : scene.HasLightmap(row);
            if (readsMask) {
                continue;
            }

            const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
            const Vec4d sphere(bounds.origin.x, bounds.origin.y, bounds.origin.z,
                               bounds.sphereRadius);
            if (auto pushed = receivers.spheres.TryPushBack(sphere); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
