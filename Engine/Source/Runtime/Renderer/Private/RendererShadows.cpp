#include "ShadowCandidate.h"
#include "UnmaskedReceivers.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/ShadowCasterLists.h>
#include <Renderer/TranslucentShadows.h>
#include <TraceCapture/TraceCpuScope.h>

// 장면 그림자 프레임이다(Docs/Design/Renderer 26.2–26.5절 RS3a): 그림자 광원 선택(directional 하나
// — priority → 휘도 → 행, local 상한 — 화면 반지름 큰 것부터), view별 CSM·공유 local 그림자 view,
// atlas 배치, 그림자 view마다 caster 판정과 묶음.
namespace rocks::render {

namespace renderer_shadows {

// 지난 표의 맵을 가리키는 불투명 그림자 칸이다(셰이더 Lighting/AtmosphereOpaqueShadow.rsh의
// source).
shader::ShaderFloat4 PreviousShadowOf(const VirtualShadowPreviousMaps& previous) noexcept {
    return shader::ShaderFloat4{ForwardLightVirtualShadowValue(previous.firstReadMap), 0.0f, 0.0f,
                                1.0f};
}

// from에서 잰 점을 to에서 잰 점으로 바꾸려고 더하는 값(cm)이다. double로 뺀 뒤 float로 준다.
shader::ShaderFloat4 OffsetCell(const Vec3d& from, const Vec3d& to) noexcept {
    const Vec3d offset = from - to;
    return shader::ShaderFloat4{static_cast<float>(offset.x), static_cast<float>(offset.y),
                                static_cast<float>(offset.z), 0.0f};
}

} // namespace renderer_shadows

namespace {

// 선형 색의 휘도(Rec.709 계수 — 그림자 directional 고르기)다.
double Luminance(const Vec3d& color) noexcept {
    return color.x * 0.2126 + color.y * 0.7152 + color.z * 0.0722;
}

// 그림자 directional로 candidate가 best보다 나은가다(priority → 휘도, 같으면 먼저 본 행).
bool BetterShadowDirectional(const RenderLightDesc& candidate,
                             const RenderLightDesc& best) noexcept {
    return candidate.forwardShadingPriority != best.forwardShadingPriority
               ? candidate.forwardShadingPriority > best.forwardShadingPriority
               : Luminance(candidate.color) > Luminance(best.color);
}

// 그림자 규칙(30.6.6절)을 적용한 광원이다.
RenderLightDesc ShadowedLight(const RenderLightDesc& light, const ShadowSettings& settings,
                              const RenderViewResult& view) noexcept {
    return ApplyLightShadowRule(
        light, ResolveLightShadowRule(light, settings.unbuilt, view.readsStaticShadows));
}

// views 가운데 이 광원의 동적 그림자를 만드는 view가 있는가다.
bool HasDynamicShadow(const RenderLightDesc& light, const ShadowSettings& settings,
                      Span<const RenderViewResult> views) noexcept {
    for (const RenderViewResult& view : views) {
        if (ResolveLightShadowRule(light, settings.unbuilt, view.readsStaticShadows).isDynamic) {
            return true;
        }
    }

    return false;
}

// 그림자 후보인 local 광원이다.
struct LocalShadowCandidate {
    ShadowCandidate candidate;
    // 구운 mask를 읽는 view와 읽지 않는 view가 쓰는가다.
    bool hasMaskedView = false;
    bool hasPlainView = false;
};

// 이 종류의 그림자 view가 받지 않는 시전 인스턴스 플래그다(53.3절). cascade는 물체별 그림자를
// 드리우는 물체를, 나머지 장면 그림자는 자기 전용만 뺀다.
uint32 ExcludedShadowCasterFlags(ShadowViewKind kind) noexcept {
    return kind == ShadowViewKind::Cascade
               ? RenderInstanceCastInsetShadow | RenderInstanceSelfShadowOnly
               : static_cast<uint32>(RenderInstanceSelfShadowOnly);
}

} // namespace

bool AnyViewDrawsPolyte(Span<const RenderViewResult> views) noexcept {
    for (const RenderViewResult& result : views) {
        if (result.view.renderPath == RenderPath::Deferred) {
            return true;
        }
    }

    return false;
}

bool ShadowCasterAnimates(const RenderScene& scene, uint32 row) noexcept {
    // 인스턴스 묶음의 자리를 바꾸면 행의 ShapeFrame이 올라 캐시를 다시 그린다. 곡선을 바꾼
    // 스플라인 메시도 같다(56.7절).
    return scene.WorldOffsetActive(row) || scene.AnimatesPixelShape(row) ||
           (scene.InstanceGroup(row) == nullptr &&
            scene.Kind(row) != RenderInstanceKind::StaticMesh &&
            scene.Kind(row) != RenderInstanceKind::SplineMesh);
}

bool ShadowCasterDeforms(const RenderScene& scene, uint32 row) noexcept {
    // 인스턴스 묶음은 깊이가 카메라에 달라지지 않을 때만 정적이다(55.5절).
    const RenderInstanceGroup* const group = scene.InstanceGroup(row);
    return ShadowCasterAnimates(scene, row) ||
           (group != nullptr && DependsOnViewDistance(group->Values()));
}

bool ShadowCasterOftenMoving(const RenderScene& scene, uint32 row) noexcept {
    return (scene.Flags(row) & RenderInstanceMovable) != 0 || ShadowCasterDeforms(scene, row);
}

double ShadowCasterSizeThreshold(const RenderScene& scene, uint32 row, bool cachesStatic,
                                 double threshold) noexcept {
    return !cachesStatic || ShadowCasterOftenMoving(scene, row) ? threshold : 0.0;
}

bool ShadowCasterMovableOnly(const RenderScene& scene, uint32 row) noexcept {
    return (scene.Flags(row) & RenderInstanceMovable) != 0 && !ShadowCasterDeforms(scene, row);
}

bool ShadowCasterIsLargeEnough(const Vec3d& origin, double radius, double threshold,
                               Span<const RenderViewResult> views) noexcept {
    bool isLarge = views.IsEmpty() || threshold <= 0.0;
    for (usize index = 0; index < views.Size() && !isLarge; ++index) {
        const RenderView& view = views[index].view;
        const Vec3d offset = origin - view.cameraLocation;
        const double scale = threshold * view.lodDistanceFactor;
        isLarge = view.projection != ViewProjection::Perspective ||
                  radius * radius > scale * scale * Dot(offset, offset);
    }

    return isLarge;
}

bool ShadowCasterInDrawDistance(const Vec3d& origin, const DrawDistanceRange& range,
                                Span<const RenderViewResult> views) noexcept {
    if (range.IsUnlimited() || views.IsEmpty()) {
        return true;
    }

    for (const RenderViewResult& result : views) {
        const RenderView& view = result.view;
        if (view.projection != ViewProjection::Perspective ||
            IsWithinDrawDistance(origin - view.cameraLocation, range, view.viewDistanceScale)) {
            return true;
        }
    }

    return false;
}

Result<void> Renderer::PushShadowView(ShadowViewSetup setup, usize firstView) noexcept {
    // 묶음은 다 만든 뒤에 목록에 넣으므로 지금 수가 만들고 있는 묶음의 번호다.
    setup.group = static_cast<uint32>(shadows_.groups.Size());
    const bool ownView =
        setup.kind == ShadowViewKind::Cascade || setup.kind == ShadowViewKind::VoxelSun;
    setup.contextView = ownView ? setup.viewIndex : static_cast<uint32>(firstView);
    return shadows_.views.TryPushBack(setup);
}

Result<void> Renderer::AddLocalShadow(const RenderLightDesc& light, uint32 lightRow,
                                      const LocalShadowResolution& resolution, usize firstView,
                                      bool isSplit, bool needsBaked) noexcept {
    const bool isSpot = light.kind == RenderLightKind::Spot;
    const uint32 faces = isSpot ? 1u : ShadowPointFaceCount;
    const UnbuiltCasterRule unbuilt =
        ResolveLightShadowRule(light, shadowSettings_.unbuilt, true).unbuiltCasters;
    const uint32 passes = isSplit && needsBaked ? 2u : 1u;
    for (uint32 pass = 0; pass < passes; ++pass) {
        for (uint32 face = 0; face < faces; ++face) {
            ShadowViewSetup setup =
                isSpot ? MakeSpotShadow(light, lightRow, resolution.innerResolution,
                                        resolution.fadeAlpha, shadowSettings_)
                       : MakePointFaceShadow(light, lightRow, face, resolution.innerResolution,
                                             resolution.fadeAlpha, shadowSettings_);
            setup.unbuiltCasters = unbuilt;
            if (isSplit) {
                setup.casters = pass == 0 ? ShadowCasterSet::Unbaked : ShadowCasterSet::Baked;
            }

            if (auto pushed = PushShadowView(setup, firstView); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> Renderer::AddShadowGroup(const RenderScene& scene, usize firstView, usize viewCount,
                                      const uint32* directionalRow) noexcept {
    const RenderLightTable& lights = scene.Lights();
    const Span<const RenderViewResult> views = Views();
    const usize endView = firstView + viewCount;
    const uint32 groupIndex = static_cast<uint32>(shadows_.groups.Size());
    ShadowViewGroup group;
    group.firstView = static_cast<uint32>(firstView);
    group.viewCount = static_cast<uint32>(viewCount);
    group.firstShadow = static_cast<uint32>(shadows_.views.Size());
    // view별 CSM(26.3절 — view 순서, 가까운 단 먼저).
    for (usize viewIndex = firstView; directionalRow != nullptr && viewIndex < endView;
         ++viewIndex) {
        const RenderLightDesc& light = lights.Desc(*directionalRow);
        const LightShadowRule rule = ResolveLightShadowRule(light, shadowSettings_.unbuilt,
                                                            views[viewIndex].readsStaticShadows);
        if (!rule.isDynamic || virtualShadows_.Reads(viewIndex, rule)) {
            continue;
        }

        const RenderLightDesc sun = ApplyLightShadowRule(light, rule);
        CsmCascade cascades[MaxShadowCascades];
        const uint32 count =
            ComputeCsmCascades(views[viewIndex].view, sun, shadowSettings_, cascades);
        for (uint32 cascade = 0; cascade < count; ++cascade) {
            ShadowViewSetup setup =
                MakeCascadeShadow(sun, *directionalRow, static_cast<uint32>(viewIndex), cascade,
                                  cascades[cascade], shadowSettings_);
            setup.unbuiltCasters = rule.unbuiltCasters;
            setup.forMaskedViews = rule.usesMask;
            // 캐시는 카메라가 조금 돌아도 저장한 그림자를 다시 쓴다. 그래서 캐시를 켠 단은 지금
            // 화면에 보이는 곳으로 좁히지 않는다.
            if (!shadowSettings_.cache.csmCaching) {
                SetCascadeReceiverPlanes(setup);
            }

            if (auto pushed = PushShadowView(setup, firstView); !pushed) {
                return pushed;
            }
        }
    }

    if (directionalRow != nullptr && shadowSettings_.perObject && viewCount > 0) {
        if (auto added = AddObjectShadows(scene, firstView, viewCount, *directionalRow); !added) {
            return added;
        }
    }

    // local은 묶음의 view들 가운데 가장 큰 화면 반지름이다(UE ShadowSetup.cpp:4300–4344). view
    // light grid에 실린 local(localCount까지)만 후보다 — 잘린 광원은 그림자 데이터를 읽지
    // 않는다(26.7절).
    Array<LocalShadowCandidate> locals(*allocator_);
    for (usize viewIndex = firstView; viewIndex < endView; ++viewIndex) {
        const RenderViewResult& view = views[viewIndex];
        for (uint32 index = 0; index < view.lightGrid.localCount; ++index) {
            const uint32 row = view.lights.local[index];
            const RenderLightDesc& desc = lights.Desc(row);
            const LightShadowRule rule =
                ResolveLightShadowRule(desc, shadowSettings_.unbuilt, view.readsStaticShadows);
            if (!rule.isDynamic || virtualShadows_.Reads(viewIndex, rule)) {
                continue;
            }

            const double radius = LocalLightScreenRadius(view.view, desc);
            LocalShadowCandidate* found = nullptr;
            for (LocalShadowCandidate& local : locals) {
                if (local.candidate.row == row) {
                    found = &local;
                }
            }

            if (found == nullptr) {
                auto pushed =
                    locals.TryEmplaceBack(LocalShadowCandidate{ShadowCandidate{row, radius}});
                if (!pushed) {
                    return Result<void>::Failure(pushed.Error());
                }

                found = pushed.Value();
            }

            found->candidate.screenRadius = math::Max(found->candidate.screenRadius, radius);
            found->hasMaskedView = found->hasMaskedView || rule.usesMask;
            found->hasPlainView = found->hasPlainView || !rule.usesMask;
        }
    }

    // local 상한(26.2절 — 화면 반지름 큰 것부터, 같으면 행).
    locals.Sort([](const LocalShadowCandidate& left, const LocalShadowCandidate& right) noexcept {
        return IsLargerShadowCandidate(left.candidate, right.candidate);
    });
    // 구운 물체를 나눠 그리는 광원이 처음 나올 때 한 번 모은다.
    UnmaskedReceivers receivers(*allocator_);
    bool hasReceivers = false;
    for (usize index = 0; index < locals.Size(); ++index) {
        if (index >= shadowSettings_.maxLocalLights) {
            shadows_.droppedLocal += groupIndex == 0 ? 1u : 0u;
            continue;
        }

        const LocalShadowCandidate& local = locals[index];
        const uint32 row = local.candidate.row;
        const RenderLightDesc& desc = lights.Desc(row);
        const bool spot = desc.kind == RenderLightKind::Spot;
        const double texelsPerPixel =
            spot ? shadowSettings_.texelsPerPixelSpot : shadowSettings_.texelsPerPixelPoint;
        const LocalShadowResolution resolution =
            ComputeLocalShadowResolution(local.candidate.screenRadius * texelsPerPixel,
                                         desc.shadowResolutionScale, shadowSettings_);
        if (resolution.innerResolution == 0) {
            continue;
        }

        if (local.hasMaskedView && !local.hasPlainView && !hasReceivers) {
            hasReceivers = true;
            if (auto collected =
                    CollectUnmaskedReceivers(scene, views.Slice(firstView, viewCount), receivers);
                !collected) {
                return collected;
            }
        }

        const bool needsBaked =
            local.hasMaskedView && (local.hasPlainView || receivers.MayReceive(desc));
        if (auto added =
                AddLocalShadow(desc, row, resolution, firstView, local.hasMaskedView, needsBaked);
            !added) {
            return added;
        }
    }

    // voxel 전용 태양 그림자(36.6e절 BW5e): VoxelConeTracing view마다 clipmap 단계마다 VoxelSun
    // view 하나(묶음 끝 — 강등·생략 우선순위가 가장 낮다). 광원은 CSM과 같은 그림자
    // directional이다. voxel 주입은 화면 묶음의 atlas를 읽으므로 묶음 0만 만든다.
    const bool voxelSun = groupIndex == 0 && directionalRow != nullptr &&
                          voxelConeTracing_.sunShadowMap &&
                          ValidateVoxelConeTracingSettings(voxelConeTracing_) == nullptr;
    for (usize viewIndex = firstView; voxelSun && viewIndex < endView; ++viewIndex) {
        const RenderView& view = views[viewIndex].view;
        if (view.indirectLighting.gi != DynamicGiMethod::VoxelConeTracing) {
            continue;
        }

        for (uint32 level = 0; level < voxelConeTracing_.levels; ++level) {
            const RenderLightDesc& sun = lights.Desc(*directionalRow);
            ShadowViewSetup setup =
                MakeVoxelSunShadow(sun, *directionalRow, static_cast<uint32>(viewIndex), level,
                                   voxelConeTracing_, views[viewIndex].view.cameraLocation);
            setup.unbuiltCasters =
                ResolveLightShadowRule(sun, shadowSettings_.unbuilt, true).unbuiltCasters;
            if (auto pushed = PushShadowView(setup, firstView); !pushed) {
                return pushed;
            }
        }
    }

    group.shadowCount = static_cast<uint32>(shadows_.views.Size()) - group.firstShadow;
    const Span<ShadowViewSetup> added =
        shadows_.views.View().Slice(group.firstShadow, group.shadowCount);
    auto packed = PackShadowAtlas(*allocator_, added, shadowSettings_.atlasMaxSize,
                                  shadowSettings_.minResolution);
    if (!packed) {
        return Result<void>::Failure(packed.Error());
    }

    group.atlas = packed.Value();
    // 강등한 그림자의 bias·snap을 새 해상도로 다시 계산한다(26.4절).
    for (ShadowViewSetup& setup : added) {
        if (setup.placed) {
            ApplyShadowResolution(lights.Desc(setup.lightRow), shadowSettings_, setup);
        }
    }

    return shadows_.groups.TryPushBack(group);
}

Result<void> Renderer::BuildVirtualShadows(const RenderScene& scene, const PolyteRowSource& polyte,
                                           Span<const uint32> casterRows, usize screenViews,
                                           const uint32* directionalRow) noexcept {
    if (!virtualShadows_.HasReaders()) {
        return Result<void>::Success();
    }

    // 지형을 대신하는 메시는 이번에 대신하는 것만 넘긴다.
    Array<uint32> rows(*allocator_);
    if (auto copied = rows.TryAppend(casterRows); !copied) {
        return copied;
    }

    terrainPolyte_.FilterInstances(scene, terrainSettings_.allowShadows, rows);
    VirtualShadowBuildInputs inputs;
    inputs.scene = &scene;
    inputs.polyte = &polyte;
    inputs.views = Views();
    inputs.screenViews = screenViews;
    inputs.directionalRow = directionalRow;
    inputs.casterRows = rows.View();
    inputs.shadows = &shadowSettings_;
    inputs.terrain = terrainSettings_.allowShadows;
    inputs.terrainPolyte = &terrainPolyte_;
    inputs.localLods = GroupShadowLods(shadows_.groups[0]);
    inputs.materials = &materials_;
    inputs.particles = &particles_;
    inputs.scheduler = scheduler_;
    return virtualShadows_.Build(inputs);
}

Result<void> Renderer::SelectSharedShadowLods(const RenderScene& scene) noexcept {
    const ShadowViewGroup& group = shadows_.groups[0];
    // 가상 그림자로 읽는 광원은 묶음의 그림자 수에 들지 않는다.
    if (group.viewCount < 2 || (group.shadowCount == 0 && !virtualShadows_.HasReaders())) {
        shadows_.instanceLods.Clear();
        return Result<void>::Success();
    }

    Array<InstanceLodCamera> cameras(*allocator_);
    uint64 key = 0;
    for (const RenderViewResult& result : Views().Slice(group.firstView, group.viewCount)) {
        const RenderView& view = result.view;
        if (auto pushed = cameras.TryPushBack(InstanceLodCamera::Of(
                view.cameraLocation, view.viewToClip, view.lodDistanceFactor));
            !pushed) {
            return pushed;
        }

        key = HashCombine(HashCombine(key, view.id.slot.index), view.id.slot.generation);
    }

    return shadows_.instanceLods.Select(scene, cameras.View(), key, scene.LastFrame(), *scheduler_,
                                        *allocator_);
}

const InstanceLodSelection* Renderer::GroupShadowLods(const ShadowViewGroup& group) const noexcept {
    return group.viewCount > 1 ? &shadows_.instanceLods : &views_[group.firstView].instanceLods;
}

const InstanceLodSelection* Renderer::ShadowLodsOf(const ShadowViewSetup& setup) const noexcept {
    switch (setup.kind) {
    case ShadowViewKind::VoxelSun:
        return nullptr;
    case ShadowViewKind::Cascade:
        return &views_[setup.contextView].instanceLods;
    default:
        return GroupShadowLods(shadows_.groups[setup.group]);
    }
}

Result<void> Renderer::BuildShadows(const RenderScene& scene, const GpuScene& gpuScene) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.BuildShadows");
    shadows_.views.Clear();
    shadows_.batches.Clear();
    shadows_.ranges.Clear();
    shadows_.staticCasters.Clear();
    shadows_.terrainDraws.Clear();
    shadows_.polyteCasters.Clear();
    shadows_.polyteBins.Clear();
    shadows_.idleMovables.Clear();
    shadows_.groups.Clear();
    shadows_.atlas = ShadowAtlasStats{};
    shadows_.droppedDirectional = 0;
    shadows_.droppedLocal = 0;
    shadows_.droppedObjects = 0;
    const RenderLightTable& lights = scene.Lights();
    const Span<const RenderViewResult> views = Views();
    // 품질 0은 동적 그림자를 만들지 않는다(53.3절 — UE r.ShadowQuality 0).
    const bool enabled = shadowSettings_.quality > 0 && !views.IsEmpty();

    // 그림자 directional(26.2절): view 상한(4)과 무관하게 장면 테이블 전체에서 하나를 고른다
    // (directional은 늘 보인다). 구운 결과가 있는 광원은 30.6.6절 규칙을 따른다.
    uint32 chosen = 0;
    bool hasDirectional = false;
    uint32 directionalCount = 0;
    for (uint32 row = 0; enabled && row < lights.RowCount(); ++row) {
        if (!lights.IsRowAlive(row) || lights.Desc(row).kind != RenderLightKind::Directional ||
            !HasDynamicShadow(lights.Desc(row), shadowSettings_, views)) {
            continue;
        }

        ++directionalCount;
        if (!hasDirectional || BetterShadowDirectional(lights.Desc(row), lights.Desc(chosen))) {
            chosen = row;
            hasDirectional = true;
        }
    }

    shadows_.droppedDirectional = directionalCount > 0 ? directionalCount - 1 : 0u;

    // 묶음(53.3절 — RS-T19): 화면 view들이 묶음 0을 같이 쓰고, capture view는 하나씩 자기 묶음을
    // 갖는다(UE는 capture 면마다 별도 장면 렌더다). 화면 view가 capture view보다 앞에 온다.
    usize firstCapture = 0;
    while (firstCapture < viewCount_ && !views_[firstCapture].reflectionCapture) {
        views_[firstCapture++].shadowGroup = 0;
    }

    if (auto begun = virtualShadows_.BeginFrame(views, enabled ? firstCapture : 0); !begun) {
        return begun;
    }

    const usize captureGroups = viewCount_ - firstCapture;
    if (auto reserved = shadows_.groups.TryReserve(captureGroups + 1); !reserved) {
        return reserved;
    }

    for (usize group = 0; group <= captureGroups; ++group) {
        const usize firstView = group == 0 ? 0 : firstCapture + group - 1;
        const usize count = group == 0 ? firstCapture : 1;
        if (group > 0) {
            views_[firstView].shadowGroup = static_cast<uint32>(group);
        }

        if (auto added = AddShadowGroup(scene, firstView, enabled ? count : 0,
                                        hasDirectional ? &chosen : nullptr);
            !added) {
            return added;
        }
    }

    shadows_.atlas = shadows_.groups[0].atlas;
    if (auto selected = SelectSharedShadowLods(scene); !selected) {
        return selected;
    }

    // caster 판정과 묶음(26.5절): 그림자를 드리우는 행만 한 번 모으고(숨은 caster도 — Visible은
    // 보지 않는다, 26.7절), point 광원은 반경 구로 한 번 거른 집합을 면 여섯이 같이 쓴다. 공간
    // 색인을 쓰는 판정은 RS-T8이다.
    Array<uint32> candidates(*allocator_);
    Array<uint32> pointCandidates(*allocator_);
    const PolyteRowSource polyteRows(scene, gpuScene, meshes_, polyte_);
    ShadowCasterLists casters(*allocator_, scene, polyteRows);
    // 이 묶음에서 구운 mask를 읽는 view에만 보이는 물체별 그림자를 받은 행이다(오름차순). 그 view의
    // cascade에서 뺀다(UE ShadowSetup.cpp:5205–5220).
    Array<uint32> projectedRows(*allocator_);
    uint32 projectedGroup = 0;
    const auto collectProjected = [&](uint32 group) noexcept -> Result<void> {
        projectedGroup = group;
        projectedRows.Clear();
        for (const ShadowViewSetup& setup : shadows_.GroupViews(group)) {
            if (setup.kind == ShadowViewKind::Object && setup.placed && setup.forMaskedViews &&
                setup.casters != ShadowCasterSet::Baked) {
                if (auto pushed = projectedRows.TryPushBack(setup.casterRow); !pushed) {
                    return pushed;
                }
            }
        }

        algo::Sort(projectedRows.View(),
                   [](uint32 left, uint32 right) noexcept { return left < right; });
        return Result<void>::Success();
    };
    if (auto collected = collectProjected(projectedGroup); !collected) {
        return collected;
    }

    VisibleInstances casterInstances[] = {VisibleInstances(*allocator_),
                                          VisibleInstances(*allocator_)};
    VisibleInstances polyteInstances[] = {VisibleInstances(*allocator_),
                                          VisibleInstances(*allocator_)};
    for (uint32 row = 0; row < scene.RowCount(); ++row) {
        const uint32 flags = scene.Flags(row);
        if (scene.IsRowAlive(row) && (flags & RenderInstanceCastShadow) != 0 &&
            scene.HasInstances(row)) {
            if (auto pushed = candidates.TryPushBack(row); !pushed) {
                return pushed;
            }
        }
    }

    if (auto built = BuildVirtualShadows(scene, polyteRows, candidates.View(), firstCapture,
                                         hasDirectional ? &chosen : nullptr);
        !built) {
        return built;
    }

    uint32 pointRow = 0;
    bool pointReady = false;
    uint32 undrawn = 0;
    if (auto reserved = shadows_.ranges.TryResize(shadows_.views.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < shadows_.views.Size(); ++index) {
        const ShadowViewSetup& setup = shadows_.views[index];
        ShadowViewBatches& range = shadows_.ranges[index];
        range = ShadowViewBatches{};
        if (!setup.placed) {
            continue;
        }

        if (setup.group != projectedGroup) {
            if (auto collected = collectProjected(setup.group); !collected) {
                return collected;
            }
        }

        const bool skipsProjected = setup.kind == ShadowViewKind::Cascade && setup.forMaskedViews;
        const uint32 excluded = ExcludedShadowCasterFlags(setup.kind);
        const ShadowViewGroup& distanceGroup = shadows_.groups[setup.group];
        // 이 그림자를 보는 화면이다: cascade와 VoxelSun은 자기 view, 나머지는 묶음의 view 전부다.
        const bool ownView =
            setup.kind == ShadowViewKind::Cascade || setup.kind == ShadowViewKind::VoxelSun;
        const Span<const RenderViewResult> shadowViews =
            ownView ? Views().Slice(setup.contextView, 1)
                    : Views().Slice(distanceGroup.firstView, distanceGroup.viewCount);
        const Span<const RenderViewResult> distanceViews =
            ShadowDistanceViews(Views(), distanceGroup, setup);
        const Array<uint32>* source = &candidates;
        if (setup.kind == ShadowViewKind::PointFace) {
            if (!pointReady || pointRow != setup.lightRow) {
                pointCandidates.Clear();
                const RenderLightDesc& light = lights.Desc(setup.lightRow);
                for (const uint32 row : candidates) {
                    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
                    const double reach = light.attenuationRadius + bounds.sphereRadius;
                    const Vec3d offset = bounds.origin - light.position;
                    if (Dot(offset, offset) <= reach * reach) {
                        if (auto pushed = pointCandidates.TryPushBack(row); !pushed) {
                            return pushed;
                        }
                    }
                }

                pointRow = setup.lightRow;
                pointReady = true;
            }

            source = &pointCandidates;
        }

        // local view(와 CSM 캐시를 켠 CSM 단)는 정적 시전 물체를 앞에, 자주 움직이는 물체를 뒤에
        // 둔다(43.5c절 BW3a·43.5d절 BW3b — 그림자 캐시가 앞 몫만 캐시한다).
        // VoxelSun·물체별 그림자·capture 묶음은 캐시하지 않아 나누지 않는다(36.6e절
        // BW5e·53.3절).
        const bool split = setup.group == 0 && (setup.kind == ShadowViewKind::Cascade
                                                    ? shadowSettings_.cache.csmCaching
                                                    : !IsOrthographicShadow(setup.kind));
        // view 상한은 묶음마다 센다(culling이 묶음마다 한 번이다).
        const bool usePolyte = index - distanceGroup.firstShadow < MaxPolyteShadowViews &&
                               AnyViewDrawsPolyte(shadowViews);
        const InstanceLodSelection* const lods = ShadowLodsOf(setup);
        // 작게 보이는 물체는 뺀다. 물체별 그림자는 그 물체가 이미 골라졌다. 캐시할 수 있는 정적
        // 몫은 카메라가 움직여도 다시 쓰므로 빼지 않는다(UE SDCM_StaticPrimitivesOnly).
        const double casterThreshold = setup.kind == ShadowViewKind::Object
                                           ? 0.0
                                           : math::Max(shadowSettings_.casterRadiusThreshold, 0.0f);
        if (auto begun = casters.Begin(split, usePolyte, lods); !begun) {
            return begun;
        }

        // voxel 태양 그림자의 지형은 voxel과 같은 heightmap이다(지형 16.6절).
        // 지형 그림자를 끄면 메시도 드리우지 않는다.
        const bool terrainPolyte =
            usePolyte && terrainSettings_.allowShadows && setup.kind != ShadowViewKind::VoxelSun;

        // directional은 카메라가 움직이면 정적 물체도 다시 그리므로 세지 않는다(43.5h절).
        const IdleMovableShadows& idle = scene.IdleMovables();
        const bool countsIdle = idle.IsCounting() && split &&
                                setup.kind != ShadowViewKind::Cascade &&
                                lights.Desc(setup.lightRow).inGameScene;
        range.idleMovableOffset = static_cast<uint32>(shadows_.idleMovables.Size());
        range.staticCasterOffset = static_cast<uint32>(shadows_.staticCasters.Size());
        // 물체별 그림자는 그 물체만 그린다(53.3절). 물체가 받는 정적 그림자는 구운 물체들을 그린다.
        if (setup.kind == ShadowViewKind::Object && setup.casters != ShadowCasterSet::Baked) {
            if (auto added = casters.Add(setup.casterRow, shadows_.staticCasters); !added) {
                return added;
            }

            source = nullptr;
        }

        for (const uint32 row : source != nullptr ? source->View() : Span<const uint32>()) {
            const uint32 flags = scene.Flags(row);
            if ((flags & excluded) != 0 ||
                !CanCastShadow(flags, setup.casters, setup.unbuiltCasters) ||
                ((flags & RenderInstancePolyteOnly) != 0 &&
                 !(terrainPolyte && terrainPolyte_.DrawsInstance(row))) ||
                (skipsProjected &&
                 algo::BinarySearch(projectedRows.View(), row) != algo::NotFound)) {
                continue;
            }

            const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
            if (!ShadowCasterOverlaps(setup, bounds.origin, bounds.sphereRadius) ||
                !ShadowCasterInDrawDistance(bounds.origin, scene.DrawDistance(row),
                                            distanceViews)) {
                continue;
            }

            // 입자의 경계는 물체 하나의 크기가 아니다.
            if (scene.Kind(row) != RenderInstanceKind::Particles &&
                !ShadowCasterIsLargeEnough(
                    bounds.origin, bounds.sphereRadius,
                    ShadowCasterSizeThreshold(scene, row, split, casterThreshold), distanceViews)) {
                continue;
            }

            if (auto added = casters.Add(row, shadows_.staticCasters); !added) {
                return added;
            }

            // GPU 행을 기다리는 물체는 Static이어도 움직임 몫에 있다.
            if (countsIdle && idle.IsIdle(scene.ShapeFrame(row)) &&
                ShadowCasterMovableOnly(scene, row) && polyteRows.HasAllGpuRows(row)) {
                if (auto pushed = shadows_.idleMovables.TryPushBack(row); !pushed) {
                    return pushed;
                }
            }
        }

        range.idleMovableCount =
            static_cast<uint32>(shadows_.idleMovables.Size()) - range.idleMovableOffset;

        // 묶음은 이 그림자에 닿는 chunk만 그린다(55.5절).
        const auto select = [&](Span<const uint32> rows, VisibleInstances& out) noexcept {
            return SelectShadowInstances(scene, setup, distanceViews, casterThreshold, split, rows,
                                         *scheduler_, *allocator_, out);
        };
        for (usize part = 0; part < 2; ++part) {
            if (auto selected = select(casters.Meshes(part != 0), casterInstances[part]);
                !selected) {
                return selected;
            }

            if (auto selected = select(casters.Polyte(part != 0), polyteInstances[part]);
                !selected) {
                return selected;
            }
        }

        if (auto appended =
                casters.AppendPolyte(polyteInstances[0], polyteInstances[1], shadows_, range);
            !appended) {
            return appended;
        }

        // 지형 caster(45.2.9절 TNR1b3 — 정적 caster, 서명은 메시 뒤)다.
        if (auto terrain = AddShadowTerrain(scene, setup, split, terrainPolyte, range); !terrain) {
            return terrain;
        }

        range.staticCasterCount =
            static_cast<uint32>(shadows_.staticCasters.Size()) - range.staticCasterOffset;
        // local 그림자를 view 여럿이 같이 쓰면 첫 view의 입자 목록이다.
        const uint32 particleView = setup.kind == ShadowViewKind::Cascade
                                        ? setup.viewIndex
                                        : static_cast<uint32>(distanceGroup.firstView);
        particles_.BeginView(ShadowParticleSortView(Views()[particleView].view));
        // 정적 몫 → 움직임 몫 순으로 pass마다 묶음을 붙인다.
        const auto append = [&](MeshPass pass, uint32& offset, uint32& count,
                                uint32& staticCount) noexcept -> Result<void> {
            offset = static_cast<uint32>(shadows_.batches.Size());
            const DrawRows parts[] = {DrawRows(casters.Meshes(false), &casterInstances[0], lods),
                                      DrawRows(casters.Meshes(true), &casterInstances[1], lods)};
            for (usize part = 0; part < 2; ++part) {
                auto appended =
                    AppendInstanceBatches(scene, gpuScene, parts[part], pass, maxInstanceIndices_,
                                          *allocator_, instanceIndices_, shadows_.batches, false,
                                          &instanceCandidates_, 0, nullptr, 0, &particles_);
                if (!appended) {
                    return Result<void>::Failure(appended.Error());
                }

                undrawn += appended.Value();
                if (part == 0) {
                    range.staticUndrawn += appended.Value();
                    staticCount = static_cast<uint32>(shadows_.batches.Size()) - offset;
                }
            }

            count = static_cast<uint32>(shadows_.batches.Size()) - offset;
            return Result<void>::Success();
        };
        if (auto appended = append(MeshPass::ShadowDepth, range.depthOffset, range.depthCount,
                                   range.depthStaticCount);
            !appended) {
            return appended;
        }

        if (auto appended = append(MeshPass::ShadowMaterial, range.materialOffset,
                                   range.materialCount, range.materialStaticCount);
            !appended) {
            return appended;
        }

        // 나누지 않은 CSM 단은 정적 몫이 없다.
        if (!split) {
            range.depthStaticCount = 0;
            range.materialStaticCount = 0;
        }
    }

    // view별 광원 데이터의 그림자 칸(26.7절 — 광원 순서는 directional 다음 local, LightGrid.cpp):
    // 그 광원의 그림자 view 데이터(view 카메라 기준, ShadowViewFloat4Count씩)를 광원 데이터 뒤에
    // 붙이고 (첫 데이터의 float4 위치, 수, fade alpha, sharpen 배율 = UE ShadowSharpen·7 + 1)을
    // 적는다. 광원 데이터가 장치 typed buffer 상한을 넘으면 그 광원은 그림자 없이 그린다(값이 바뀔
    // 때 Warning).
    uint32 overLimit = 0;
    // 구름 불투명 그림자(44.5d절 VC4b2 — UE GetFirstWholeSceneShadowMap, CSM은 먼 단부터 정렬):
    // 대기 광원 0이 그림자 directional이고 castShadowsOnClouds면 view마다 그 광원의 배치된 가장 먼
    // cascade 데이터 위치를 구름 상수에 넣는다.
    const RenderLightDesc* cloudLight = lights.AtmosphereLight(0);
    const bool cloudOpaqueShadow = hasDirectional &&
                                   volumetricCloud_.sampleAtmosphericLightShadowmap &&
                                   cloudLight != nullptr && cloudLight == &lights.Desc(chosen) &&
                                   cloudLight->castShadowsOnClouds;
    // 실시간 sky light capture 구름의 불투명 그림자(44.5f절 VC6d3 — UE :494–545): CVar를 켜면
    // 주 view(capture가 아닌 첫 view)의 대기 광원 0 whole-scene 그림자(위 구름 불투명 그림자와 같은
    // 단)를 읽는다. UE는 이때 광원의 castShadowsOnClouds·sample_atmospheric_light_shadowmap을 보지
    // 않는다(CloudRC.bSkipAtmosphericLightShadowmap = !ShadowFromOpaque).
    const bool captureOpaqueShadow = hasDirectional && skyLight_.cloud &&
                                     volumetricCloud_.skyCaptureShadowFromOpaque &&
                                     cloudLight != nullptr && cloudLight == &lights.Desc(chosen);
    const ShadowViewSetup* captureShadowSetup = nullptr;
    // 그 화면이 가상 그림자로 읽으면 단이 없다. capture는 지난 프레임의 표를 읽는다
    // (Docs/Design/VirtualShadows 8.4절).
    bool captureShadowChosen = false;
    VirtualShadowPreviousMaps capturePrevious;
    Vec3d captureViewCamera;
    // 대기의 불투명 그림자(53.6절 — UE bCastShadowsOnAtmosphere·r.SkyAtmosphere.
    // SampleLightShadowmap): 대기 광원 0·1 가운데 그림자 directional이고 castShadowsOnAtmosphere인
    // 광원은 view마다 같은 단(배치된 가장 먼 cascade)을 대기 적분이 읽는다.
    uint32 skyShadowLight = VolumetricCloudShadowMaxLights;
    for (uint32 index = 0; index < VolumetricCloudShadowMaxLights && hasDirectional &&
                           shadowSettings_.atmosphereSampleLightShadowmap;
         ++index) {
        const RenderLightDesc* light = lights.AtmosphereLight(index);
        if (skyShadowLight == VolumetricCloudShadowMaxLights && light != nullptr &&
            light == &lights.Desc(chosen) && light->castShadowsOnAtmosphere) {
            skyShadowLight = index;
        }
    }

    const bool skyOpaqueShadow = skyShadowLight < VolumetricCloudShadowMaxLights;
    for (usize viewIndex = 0; viewIndex < viewCount_; ++viewIndex) {
        RenderViewResult& result = views_[viewIndex];
        ViewLightGrid& grid = result.lightGrid;
        const ShadowViewGroup& group = shadows_.groups[result.shadowGroup];
        const Span<const ShadowViewSetup> groupShadows = shadows_.GroupViews(result.shadowGroup);
        // 구름·대기 불투명 그림자가 읽는 단(배치된 가장 먼 cascade)의 광원 데이터 위치다.
        bool farCascadeFound = false;
        usize farCascadeAt = 0;
        const ShadowViewSetup* captureFound = nullptr;
        const auto fill = [&](usize slot, uint32 row) noexcept -> Result<void> {
            const RenderLightDesc& desc = lights.Desc(row);
            const usize base = grid.forwardLightData.Size();
            uint32 count = 0;
            // directional의 물체별 그림자 수다(53.3절 — 칸 8.x. cascade 뒤에 이어진다).
            uint32 objectCount = 0;
            // 구운 물체만 그린 local view 수다(30.6.6절 — 동적 view 뒤에 이어진다).
            uint32 bakedCount = 0;
            // atlas에 배치한 가장 먼 cascade의 끝과, 배치하지 못한 cascade가 있는가다.
            double placedCascadeEnd = 0.0;
            bool hasDroppedCascade = false;
            float fade = 1.0f;
            const LightShadowRule rule =
                ResolveLightShadowRule(desc, shadowSettings_.unbuilt, result.readsStaticShadows);
            // 가상 그림자로 읽는 광원은 맵 번호를 적는다(Docs/Design/VirtualShadows 8.2절). atlas의
            // view는 자기에게만 드리우는 물체별 그림자뿐이다.
            const uint32 virtualLight = virtualShadows_.LightOf(row, viewIndex);
            const bool isVirtual = virtualLight != NoVirtualShadow;
            for (const ShadowViewSetup& setup : groupShadows) {
                // VoxelSun은 voxel 주입만 읽는다(36.6e절 BW5e — 화면 조명 칸에 넣지 않는다).
                // 다른 view만 쓰는 그림자도 넣지 않는다.
                const bool mine =
                    rule.isDynamic && setup.lightRow == row &&
                    setup.kind != ShadowViewKind::VoxelSun &&
                    (setup.kind != ShadowViewKind::Cascade || setup.viewIndex == viewIndex) &&
                    (setup.kind != ShadowViewKind::Object || !setup.forMaskedViews ||
                     rule.usesMask) &&
                    (!isVirtual || setup.selfShadowOnly);
                if (!mine) {
                    continue;
                }

                if (grid.forwardLightData.Size() + ShadowViewFloat4Count > maxLightGridEntries_) {
                    // 넘치면 이 광원의 그림자를 모두 뺀다.
                    if (auto resized = grid.forwardLightData.TryResize(base); !resized) {
                        return resized;
                    }

                    count = 0;
                    objectCount = 0;
                    bakedCount = 0;
                    ++overLimit;
                    farCascadeFound = farCascadeFound && row != chosen;
                    captureFound = row == chosen ? nullptr : captureFound;
                    break;
                }

                if (count == 0 && setup.kind != ShadowViewKind::Object) {
                    fade = setup.fadeAlpha;
                }

                const usize at = grid.forwardLightData.Size();
                if (auto resized = grid.forwardLightData.TryResize(at + ShadowViewFloat4Count);
                    !resized) {
                    return resized;
                }

                PackShadowViewData(setup, desc, shadowSettings_, result.view.cameraLocation,
                                   group.atlas.size, &grid.forwardLightData[at]);
                if ((cloudOpaqueShadow || skyOpaqueShadow) && row == chosen &&
                    setup.kind == ShadowViewKind::Cascade && setup.placed) {
                    farCascadeFound = true;
                    farCascadeAt = at;
                }

                if (captureOpaqueShadow && row == chosen && setup.kind == ShadowViewKind::Cascade &&
                    setup.placed) {
                    captureFound = &setup;
                }

                if (setup.kind == ShadowViewKind::Cascade) {
                    hasDroppedCascade = hasDroppedCascade || !setup.placed;
                    placedCascadeEnd = setup.placed
                                           ? math::Max(placedCascadeEnd, setup.cascade.splitFar)
                                           : placedCascadeEnd;
                }

                if (setup.kind == ShadowViewKind::Object) {
                    ++objectCount;
                } else if (setup.casters == ShadowCasterSet::Baked) {
                    ++bakedCount;
                } else {
                    ++count;
                }
            }

            if (bakedCount > 0) {
                grid.forwardLightData[slot * ForwardLightFloat4Count + 5].z +=
                    static_cast<float>(ForwardLightFlagStaticCasters);
            }

            if (desc.kind == RenderLightKind::Directional) {
                grid.forwardLightData[slot * ForwardLightFloat4Count + 8].x =
                    static_cast<float>(objectCount);
                // 구운 그림자 mask를 쓰면 CSM이 끝나는 거리에서 구운 값으로 넘어간다(30.6.6절
                // RS7e2b). atlas가 모자라 뺀 먼 cascade의 자리도 구운 값이다.
                if (count > 0 && rule.usesMask) {
                    const RenderLightDesc sun = ApplyLightShadowRule(desc, rule);
                    const ShadowDistanceFade distanceFade =
                        hasDroppedCascade
                            ? MakeShadowDistanceFade(
                                  placedCascadeEnd,
                                  static_cast<double>(sun.shadowDistanceFadeoutFraction))
                            : ComputeShadowDistanceFade(sun, shadowSettings_);
                    shader::ShaderFloat4& cell =
                        grid.forwardLightData[slot * ForwardLightFloat4Count + 7];
                    cell.x = static_cast<float>(distanceFade.scale);
                    cell.y = static_cast<float>(distanceFade.offset);
                }
            }

            float shadowMaps = static_cast<float>(count);
            if (isVirtual) {
                shadowMaps = ForwardLightVirtualShadowValue(
                    virtualShadows_.Maps()->FirstReadMap(virtualLight));
                fade = virtualShadows_.FadeOf(virtualLight);
            }

            grid.forwardLightData[slot * ForwardLightFloat4Count + 6] = shader::ShaderFloat4{
                static_cast<float>(base), shadowMaps, fade, desc.shadowSharpen * 7.0f + 1.0f};
            return Result<void>::Success();
        };

        usize slot = 0;
        for (const uint32 row : result.lights.directional) {
            if (auto filled = fill(slot++, row); !filled) {
                return filled;
            }
        }

        for (uint32 index = 0; index < grid.localCount; ++index) {
            if (auto filled = fill(slot++, result.lights.local[index]); !filled) {
                return filled;
            }
        }

        result.volumetricCloudConstants.cloudOpaqueShadow =
            shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
        for (shader::ShaderFloat4& shadow : result.skyOpaqueShadow) {
            shadow = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
        }

        result.volumetricCloudConstants.cloudOpaqueShadowLevelOffset = {};
        result.volumetricCloudConstants.cloudOpaqueShadowMapOffset = {};
        result.skyLutReadsPreviousShadow = false;
        result.skyLutOpaqueShadowMapOffset = {};
        for (shader::ShaderFloat4& shadow : result.skyLutOpaqueShadow) {
            shadow = {};
        }

        // 이 화면이 그 광원을 가상 그림자로 읽으면 단이 없다. 맵 번호를 적는다(음수 —
        // Docs/Design/VirtualShadows 8.4절).
        const uint32 virtualSun =
            hasDirectional ? virtualShadows_.LightOf(chosen, viewIndex) : NoVirtualShadow;
        const VirtualShadowPreviousMaps previousSun =
            virtualSun != NoVirtualShadow ? virtualShadows_.Maps()->Previous(virtualSun)
                                          : VirtualShadowPreviousMaps{};
        // 하늘빛 capture는 특정 화면의 것이 아니다. 묶음 0에서 그 그림자를 읽는 첫 화면의 것을
        // 쓴다.
        if (captureOpaqueShadow && !captureShadowChosen && result.shadowGroup == 0 &&
            !result.skyLightCapture && !result.reflectionCapture &&
            (virtualSun != NoVirtualShadow || captureFound != nullptr)) {
            captureShadowChosen = true;
            captureShadowSetup = captureFound;
            capturePrevious = previousSun;
            captureViewCamera = result.view.cameraLocation;
        }

        if (virtualSun != NoVirtualShadow || farCascadeFound) {
            const ShadowDistanceFade fade = ComputeShadowDistanceFade(
                ShadowedLight(lights.Desc(chosen), shadowSettings_, result), shadowSettings_);
            const shader::ShaderFloat4 shadow =
                virtualSun != NoVirtualShadow
                    ? shader::ShaderFloat4{ForwardLightVirtualShadowValue(
                                               virtualShadows_.Maps()->FirstReadMap(virtualSun)),
                                           0.0f, 0.0f, 1.0f}
                    : shader::ShaderFloat4{static_cast<float>(farCascadeAt),
                                           static_cast<float>(fade.scale),
                                           static_cast<float>(fade.offset), 1.0f};
            if (result.volumetricCloud && cloudOpaqueShadow) {
                result.volumetricCloudConstants.cloudOpaqueShadow = shadow;
            }

            if (result.skyAtmosphere && skyOpaqueShadow) {
                result.skyOpaqueShadow[skyShadowLight] = shadow;
                // 대기 LUT은 이 화면의 표보다 먼저 돈다. 둘째 화면부터는 앞 화면이 페이지를 새로
                // 준 뒤이므로 지난 거친 페이지가 그대로일 때만 읽는다.
                result.skyLutReadsPreviousShadow = virtualSun != NoVirtualShadow;
                if (!previousSun.IsNone() &&
                    (virtualShadows_.NumberOf(viewIndex) == 0 || previousSun.survivesFirstRun)) {
                    result.skyLutOpaqueShadow[skyShadowLight] =
                        renderer_shadows::PreviousShadowOf(previousSun);
                    result.skyLutOpaqueShadowMapOffset = renderer_shadows::OffsetCell(
                        result.view.cameraLocation, previousSun.camera);
                }
            }
        }
    }

    // capture 구름 불투명 그림자 데이터(44.5f절 VC6d3): 고른 cascade를 capture 위치 기준으로 다시
    // 묶어(face view의 translated world가 capture 위치다) face 구름 상수가 그 첫 칸을 가리킨다.
    skyLight_.cloudOpaqueShadow = false;
    // capture는 어느 화면의 표보다도 먼저 돈다.
    skyLight_.cloudVirtualShadow = !capturePrevious.IsNone();
    if (captureShadowSetup != nullptr) {
        PackShadowViewData(*captureShadowSetup, *cloudLight, shadowSettings_,
                           skyLight_.desc.capturePosition, shadows_.atlas.size,
                           skyLight_.cloudOpaqueShadowData);
        const ShadowDistanceFade fade = ComputeShadowDistanceFade(
            ShadowedLight(*cloudLight, shadowSettings_, views[captureShadowSetup->viewIndex]),
            shadowSettings_);
        for (SkyCloudCaptureFace& face : skyLight_.cloudFaces) {
            face.cloudConstants.cloudOpaqueShadow = shader::ShaderFloat4{
                0.0f, static_cast<float>(fade.scale), static_cast<float>(fade.offset), 1.0f};
        }

        skyLight_.cloudOpaqueShadow = true;
    } else if (skyLight_.cloudVirtualShadow) {
        // face 구름의 표본 위치는 capture의 위치에서 잰다.
        const Vec3d& origin = skyLight_.desc.capturePosition;
        for (SkyCloudCaptureFace& face : skyLight_.cloudFaces) {
            face.cloudConstants.cloudOpaqueShadow =
                renderer_shadows::PreviousShadowOf(capturePrevious);
            face.cloudConstants.cloudOpaqueShadowLevelOffset =
                renderer_shadows::OffsetCell(origin, captureViewCamera);
            face.cloudConstants.cloudOpaqueShadowMapOffset =
                renderer_shadows::OffsetCell(origin, capturePrevious.camera);
        }
    }

    if (overLimit != lastShadowOverLimit_ && overLimit > 0) {
        Log::Warning(
            LogRenderer,
            "{Count} light shadows do not fit the light data buffer (device typed buffer of "
            "{Limit} elements) and are drawn without shadows",
            overLimit, maxLightGridEntries_);
    }

    lastShadowOverLimit_ = overLimit;
    undrawnInstances_ += undrawn;
    // 그리지 못한 그림자 인스턴스는 수가 바뀔 때 한 번 알린다(view 묶음을 먼저 만들어 view 그리기는
    // 밀리지 않는다).
    if (undrawn != lastShadowUndrawn_ && undrawn > 0) {
        Log::Error(
            LogRenderer,
            "InstanceIndices exceed {Limit} entries: {Count} shadow instances were not drawn "
            "this frame",
            maxInstanceIndices_, undrawn);
    }

    lastShadowUndrawn_ = undrawn;
    // capture 묶음의 강등·생략은 화면 그림자와 따로 알린다(53.3절).
    ShadowAtlasStats capture;
    for (usize group = 1; group < shadows_.groups.Size(); ++group) {
        capture.demoted += shadows_.groups[group].atlas.demoted;
        capture.dropped += shadows_.groups[group].atlas.dropped;
    }

    if (capture.demoted + capture.dropped > 0 && !captureShadowOverflowLogged_) {
        captureShadowOverflowLogged_ = true;
        Log::Warning(LogRenderer,
                     "Shadow atlases of scene captures are full: {Demoted} shadows were drawn at a "
                     "lower resolution and {Dropped} lights are drawn without shadows",
                     capture.demoted, capture.dropped);
    }

    if (shadows_.droppedObjects != lastShadowDroppedObjects_) {
        if (shadows_.droppedObjects > 0) {
            Log::Warning(LogRenderer,
                         "{Count} objects over the limit of {Limit} are drawn without a shadow of "
                         "their own",
                         shadows_.droppedObjects, shadowSettings_.maxObjects);
        }

        lastShadowDroppedObjects_ = shadows_.droppedObjects;
    }

    // 생략·강등은 수가 바뀔 때 Warning 한 번이다(26.4절 — 조용히 빠뜨리지 않는다).
    if (shadows_.atlas.demoted != lastShadowDemoted_ ||
        shadows_.atlas.dropped != lastShadowDropped_) {
        if (shadows_.atlas.demoted > 0 || shadows_.atlas.dropped > 0) {
            Log::Warning(LogRenderer,
                         "Shadow atlas ({Size} texels) is full: {Demoted} shadows were drawn at a "
                         "lower resolution and {Dropped} lights are drawn without shadows",
                         shadows_.atlas.size, shadows_.atlas.demoted, shadows_.atlas.dropped);
        }

        lastShadowDemoted_ = shadows_.atlas.demoted;
        lastShadowDropped_ = shadows_.atlas.dropped;
    }

    if (shadows_.droppedDirectional != lastShadowDroppedDirectional_ ||
        shadows_.droppedLocal != lastShadowDroppedLocal_) {
        if (shadows_.droppedDirectional > 0 || shadows_.droppedLocal > 0) {
            Log::Warning(LogRenderer,
                         "{Directional} shadow casting directional lights beyond the first and "
                         "{Local} local lights over the limit of {Limit} are drawn without shadows",
                         shadows_.droppedDirectional, shadows_.droppedLocal,
                         shadowSettings_.maxLocalLights);
        }

        lastShadowDroppedDirectional_ = shadows_.droppedDirectional;
        lastShadowDroppedLocal_ = shadows_.droppedLocal;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
