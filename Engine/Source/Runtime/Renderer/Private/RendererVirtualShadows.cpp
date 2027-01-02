#include <Renderer/RendererVirtualShadows.h>

#include <Core/Containers/BitArray.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/LightShadowRule.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RayShadowLights.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowSurfaceCells.h>
#include <TraceCapture/TraceCounter.h>

namespace rocks::render {

namespace renderer_virtual_shadows {

// 화면의 bit를 uint32 하나에 담는다. 이보다 많은 화면은 atlas를 읽는다.
constexpr usize MaxViews = 32;

// 풀에 그리지 않는 물체다. 자기에게만 드리우는 그림자는 받는 화소마다 답이 다르다(6.5절).
constexpr uint32 ExcludedFlags = RenderInstanceSelfShadowOnly;

// 광원마다 그리는 인스턴스를 층을 정하는 까닭별로 더한 것이다(Docs/Design/VirtualShadows 14.9절).
TraceCounter StillCounter{"virtual_shadow.casters.still", TraceCounterKind::Integer,
                          TraceCounterUnit::Count, TraceCounterMode::Always};
TraceCounter OffsetCounter{"virtual_shadow.casters.offset_by_distance", TraceCounterKind::Integer,
                           TraceCounterUnit::Count, TraceCounterMode::Always};
TraceCounter DeformingCounter{"virtual_shadow.casters.deforming", TraceCounterKind::Integer,
                              TraceCounterUnit::Count, TraceCounterMode::Always};
TraceCounter MovingCounter{"virtual_shadow.casters.moving", TraceCounterKind::Integer,
                           TraceCounterUnit::Count, TraceCounterMode::Always};

void Report(const VirtualShadowCasterTally& tally) noexcept {
    StillCounter.Set(static_cast<int64>(tally.still));
    OffsetCounter.Set(static_cast<int64>(tally.offsetByDistance));
    DeformingCounter.Set(static_cast<int64>(tally.deforming));
    MovingCounter.Set(static_cast<int64>(tally.moving));
}

uint64 KeyOf(SlotHandle slot) noexcept {
    return (uint64{slot.generation} << 32) | slot.index;
}

SlotHandle SlotOfKey(uint64 key) noexcept {
    return SlotHandle{static_cast<uint32>(key), static_cast<uint32>(key >> 32)};
}

// 화면의 key를 겹치지 않게 모은다. 물체의 상태가 화면마다 칸을 갖고, 그 칸의 수에 상한이 있다.
struct ViewKeys {
    // 이미 있거나 넣었으면 참이다. 칸이 모자라면 거짓이다.
    bool Add(uint64 key) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (keys[index] == key) {
                return true;
            }
        }

        if (count == VirtualShadowViewSlots) {
            return false;
        }

        keys[count++] = key;
        return true;
    }

    uint64 keys[VirtualShadowViewSlots] = {};
    uint32 count = 0;
};

static_assert(MaxViews <= VirtualShadowViewSlots);

} // namespace renderer_virtual_shadows

// 화면들이 가상 그림자로 읽는 지역 광원 하나다.
struct RendererVirtualShadows::LocalLight {
    uint32 row = 0;
    uint32 readers = 0;
    // 광선 추적 마스크를 읽는 화면이다.
    uint32 tracing = 0;
    // 단계나 mip을 고르는 치우침이다.
    double bias = 0.0;
    // 화면들 가운데 가장 큰 화면 반지름(픽셀), 가장 또렷한 mip, 가장 가까운 거리(cm)다.
    double screenRadius = 0.0;
    double finestMip = NumericLimits<double>::Max();
    double distance = NumericLimits<double>::Max();
};

RendererVirtualShadows::RendererVirtualShadows(Allocator& allocator) noexcept
    : allocator_(&allocator), scenes_(allocator), readers_(allocator), views_(allocator),
      lights_(allocator), invalidations_(allocator), polyteChunks_(allocator) {
}

void RendererVirtualShadows::SetSettings(const VirtualShadowSettings& settings) noexcept {
    const VirtualShadowSettings clamped = ClampVirtualShadowSettings(settings);
    if (clamped == settings_) {
        return;
    }

    settings_ = clamped;
    unavailable_ = false;
}

void RendererVirtualShadows::SetCaps(const VirtualShadowCaps& caps) noexcept {
    caps_ = caps;
}

void RendererVirtualShadows::MarkUnavailable(const char* stage, const char* reason) noexcept {
    if (!unavailable_) {
        unavailable_ = true;
        Log::Error(LogRenderer,
                   "Virtual shadow maps cannot be drawn ({Stage}: {Reason}); the shadow atlas is "
                   "used until the engine shaders are opened again or the settings change",
                   stage, reason);
    }
}

Result<void> RendererVirtualShadows::BeginFrame(Span<const RenderViewResult> views,
                                                usize screenViews) noexcept {
    ClearFrame();
    if (settings_.enabled && !caps_.supported && !unsupportedReported_) {
        unsupportedReported_ = true;
        Log::Info(LogRenderer, "Virtual shadow maps need a device with 64-bit image atomics and "
                               "passes without targets (D3D12 or Vulkan) and their shaders in the "
                               "engine shader set; the shadow atlas is used (reported once)");
    }

    if (!IsUsable()) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < screenViews; ++index) {
        const RenderViewResult& view = views[index];
        // 광선 그림자를 읽을 수 있는 화면의 조건(Deferred, 직접광, 보기 모드와 경로 추적이 아님)과
        // 같다.
        if (readers_.Size() == renderer_virtual_shadows::MaxViews || view.reflectionCapture ||
            view.skyLightCapture || !ViewReadsRayShadows(view.view)) {
            continue;
        }

        if (auto pushed = readers_.TryPushBack(static_cast<uint32>(index)); !pushed) {
            readers_.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool RendererVirtualShadows::Reads(usize viewIndex, const LightShadowRule& rule) const noexcept {
    return rule.isDynamic && !rule.usesMask && NumberOf(viewIndex) != NoVirtualShadow;
}

uint32 RendererVirtualShadows::NumberOf(usize viewIndex) const noexcept {
    for (usize number = 0; number < readers_.Size(); ++number) {
        if (readers_[number] == viewIndex) {
            return static_cast<uint32>(number);
        }
    }

    return NoVirtualShadow;
}

uint32 RendererVirtualShadows::LightOf(uint32 lightRow, usize viewIndex) const noexcept {
    const uint32 number = NumberOf(viewIndex);
    if (number == NoVirtualShadow) {
        return NoVirtualShadow;
    }

    for (usize index = 0; index < lights_.Size(); ++index) {
        if (lights_[index].row == lightRow && ((lights_[index].readers >> number) & 1u) != 0) {
            return static_cast<uint32>(index);
        }
    }

    return NoVirtualShadow;
}

bool RendererVirtualShadows::IsRead(uint32 lightRow) const noexcept {
    for (const Light& light : lights_) {
        if (light.row == lightRow && light.readers != 0) {
            return true;
        }
    }

    return false;
}

float RendererVirtualShadows::FadeOf(uint32 light) const noexcept {
    return lights_[light].fade;
}

Result<void> RendererVirtualShadows::ReportUndrawnMeshes(usize number,
                                                         Span<const uint32> draws) noexcept {
    if (state_ == nullptr || draws.IsEmpty()) {
        return Result<void>::Success();
    }

    const VirtualShadowMeshDraws& meshes = views_[number]->draws;
    BitArray undrawn(*allocator_);
    if (auto sized = undrawn.TryResize(meshes.Draws().Size()); !sized) {
        return sized;
    }

    for (const uint32 draw : draws) {
        undrawn[draw] = true;
    }

    const auto uses = [&](const ElementRange& range) noexcept {
        for (const uint32 draw : meshes.DrawLists().Slice(range.first, range.count)) {
            if (undrawn[draw]) {
                return true;
            }
        }

        return false;
    };
    for (const ShadowRowDraws& row : meshes.Rows()) {
        if (uses(row.uprightDraws) || uses(row.mirroredDraws)) {
            state_->ReportUndrawn(row.row);
        }
    }

    // 입자는 늘 변하므로 적을 것이 없다.
    for (const VirtualShadowViewRow& row : meshes.ViewRows()) {
        if (row.terrain && uses(row.draws)) {
            state_->ReportUndrawnTerrain(row.row);
        }
    }

    return Result<void>::Success();
}

void RendererVirtualShadows::ReportUndrawnBins(const PolyteRowSource& polyte,
                                               Span<const uint32> bins) noexcept {
    if (state_ != nullptr) {
        state_->ReportUndrawnBins(polyte, bins);
    }
}

void RendererVirtualShadows::ReportPages(RenderSceneId scene,
                                         const VirtualShadowPageStats& stats) noexcept {
    for (UniquePtr<SceneMaps>& entry : scenes_) {
        if (entry->scene == scene) {
            entry->pressure.Report(stats, settings_.maxPages);
            return;
        }
    }
}

VirtualShadowLightStats RendererVirtualShadows::LightStats() const noexcept {
    VirtualShadowLightStats stats;
    if (maps_ != nullptr) {
        stats.lights = maps_->LightCount();
        stats.loweredLights = maps_->LoweredLights();
        stats.smallLights = maps_->SmallLights();
        stats.deferredLights = maps_->DeferredLights();
    }

    return stats;
}

void RendererVirtualShadows::ClearFrame() noexcept {
    readers_.Clear();
    maps_ = nullptr;
    state_ = nullptr;
    poolBias_ = 0.0;
    viewCount_ = 0;
    lights_.Clear();
    invalidations_.Clear();
    polyteChunks_.Clear();
}

void RendererVirtualShadows::RemoveScene(RenderSceneId scene) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->scene == scene) {
            ClearFrame();
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

Result<RendererVirtualShadows::SceneMaps*>
RendererVirtualShadows::MapsFor(RenderSceneId scene) noexcept {
    for (UniquePtr<SceneMaps>& entry : scenes_) {
        if (entry->scene == scene) {
            return Result<SceneMaps*>::Success(entry.Get());
        }
    }

    auto created = UniquePtr<SceneMaps>::TryMake(*allocator_, *allocator_, scene);
    if (!created) {
        return Result<SceneMaps*>::Failure(created.Error());
    }

    if (auto pushed = scenes_.TryPushBack(Move(created.Value())); !pushed) {
        return Result<SceneMaps*>::Failure(pushed.Error());
    }

    return Result<SceneMaps*>::Success(scenes_.Last().Get());
}

bool RendererVirtualShadows::TracesRays(const RenderViewResult& view,
                                        RenderLightId light) noexcept {
    for (const RayShadowLight& traced : view.rayShadows) {
        if (traced.id == light) {
            return true;
        }
    }

    return false;
}

Result<void> RendererVirtualShadows::SelectLocalLights(const VirtualShadowBuildInputs& inputs,
                                                       const VirtualShadowMapList& maps,
                                                       Array<LocalLight>& out) const noexcept {
    const RenderLightTable& table = inputs.scene->Lights();
    for (usize number = 0; number < readers_.Size(); ++number) {
        const RenderViewResult& view = inputs.views[readers_[number]];
        // light grid에 들지 못한 광원은 화면이 읽지 않는다.
        for (uint32 index = 0; index < view.lightGrid.localCount; ++index) {
            const uint32 row = view.lights.local[index];
            const RenderLightDesc& desc = table.Desc(row);
            const LightShadowRule rule =
                ResolveLightShadowRule(desc, inputs.shadows->unbuilt, view.readsStaticShadows);
            if (!Reads(readers_[number], rule)) {
                continue;
            }

            LocalLight* found = nullptr;
            for (LocalLight& light : out) {
                found = light.row == row ? &light : found;
            }

            if (found == nullptr) {
                auto pushed = out.TryEmplaceBack(LocalLight{});
                if (!pushed) {
                    return Result<void>::Failure(pushed.Error());
                }

                found = pushed.Value();
                found->row = row;
                const double movement =
                    maps.Movement(renderer_virtual_shadows::KeyOf(table.IdOf(row).slot), 0, desc);
                found->bias = VirtualShadowSettingBias(settings_.localBias, movement,
                                                       desc.shadowResolutionScale) +
                              poolBias_;
            }

            const uint32 bit = 1u << number;
            found->readers |= bit;
            found->tracing |= TracesRays(view, table.IdOf(row)) ? bit : 0u;
            found->screenRadius =
                math::Max(found->screenRadius, LocalLightScreenRadius(view.view, desc));
            found->finestMip =
                math::Min(found->finestMip, VirtualShadowFinestMip(view.view, desc, found->bias));
            found->distance =
                math::Min(found->distance, (desc.position - view.view.cameraLocation).Length());
        }
    }

    // 화면마다의 목록은 크기 차례라 프레임마다 바뀐다. 맵의 자리가 바뀌지 않게 장면의 행 차례로
    // 한다.
    out.Sort([](const LocalLight& left, const LocalLight& right) noexcept {
        return left.row < right.row;
    });
    return Result<void>::Success();
}

Result<void> RendererVirtualShadows::AddLocalLights(const VirtualShadowBuildInputs& inputs,
                                                    VirtualShadowMapList& maps) noexcept {
    Array<LocalLight> locals(*allocator_);
    if (auto selected = SelectLocalLights(inputs, maps, locals); !selected) {
        return selected;
    }

    const RenderLightTable& table = inputs.scene->Lights();
    const ShadowSettings& shadows = *inputs.shadows;
    for (const LocalLight& local : locals) {
        const RenderLightDesc& desc = table.Desc(local.row);
        const double texelsPerPixel = desc.kind == RenderLightKind::Spot
                                          ? shadows.texelsPerPixelSpot
                                          : shadows.texelsPerPixelPoint;
        // 화면에서 작은 광원은 atlas와 같은 크기에서 그림자가 옅어지다 사라진다.
        const LocalShadowResolution resolution = ComputeLocalShadowResolution(
            local.screenRadius * texelsPerPixel, desc.shadowResolutionScale, shadows);
        if (resolution.innerResolution == 0) {
            continue;
        }

        const auto added =
            maps.AddLocalLight(renderer_virtual_shadows::KeyOf(table.IdOf(local.row).slot), desc,
                               local.finestMip, local.distance, poolBias_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        maps.SetDetailBias(added.Value(), local.bias);
        // 맵은 화면들이 함께 쓰므로 한 화면이라도 화소에서 읽으면 화소로 요청한다.
        if (local.tracing == local.readers) {
            maps.SetCoarseOnly(added.Value());
        }

        Light light;
        light.row = local.row;
        light.readers = local.readers;
        light.fade = resolution.fadeAlpha;
        if (auto pushed = lights_.TryPushBack(light); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> RendererVirtualShadows::AddDirectionalLights(const VirtualShadowBuildInputs& inputs,
                                                          VirtualShadowMapList& maps) noexcept {
    if (inputs.directionalRow == nullptr) {
        return Result<void>::Success();
    }

    const uint32 row = *inputs.directionalRow;
    const RenderLightTable& table = inputs.scene->Lights();
    const RenderLightDesc& desc = table.Desc(row);
    for (usize number = 0; number < readers_.Size(); ++number) {
        const RenderViewResult& view = inputs.views[readers_[number]];
        const LightShadowRule rule =
            ResolveLightShadowRule(desc, inputs.shadows->unbuilt, view.readsStaticShadows);
        if (!Reads(readers_[number], rule)) {
            continue;
        }

        const uint64 lightKey = renderer_virtual_shadows::KeyOf(table.IdOf(row).slot);
        const uint64 viewKey = renderer_virtual_shadows::KeyOf(view.view.id.slot);
        const double movement = maps.Movement(lightKey, viewKey, desc);
        const auto added = maps.AddClipmap(lightKey, static_cast<uint32>(number), viewKey, desc,
                                           view.view.cameraLocation);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        const double setting = VirtualShadowSettingBias(settings_.directionalBias, movement,
                                                        desc.shadowResolutionScale);
        const double screen = VirtualShadowScreenBias(view.view);
        int32 worldOffsetShift = VirtualShadowOrthographicShift;
        if (view.view.projection == ViewProjection::Orthographic) {
            maps.SetDetailBias(added.Value(), setting + screen + poolBias_);
            maps.SetDynamicDepthEnd(added.Value(), 0.0);
        } else {
            const double bias = VirtualShadowClipmapBias(setting, screen, poolBias_);
            worldOffsetShift = VirtualShadowWorldOffsetShift(bias, settings_.worldOffsetLodBias);
            maps.SetDetailBias(added.Value(), bias);
            maps.SetWorldOffsetShift(added.Value(), worldOffsetShift);
            maps.SetDynamicDepthEnd(added.Value(), bias);
        }

        if (TracesRays(view, table.IdOf(row))) {
            maps.SetCoarseOnly(added.Value());
        }

        Light light;
        light.row = row;
        light.view = static_cast<uint32>(number);
        light.readers = 1u << number;
        light.worldOffsetShift = worldOffsetShift;
        if (auto pushed = lights_.TryPushBack(light); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> RendererVirtualShadows::KeepIdleLights(const RenderLightTable& lights,
                                                    Span<const RenderViewResult> views,
                                                    VirtualShadowMapList& maps) const noexcept {
    Array<VirtualShadowMissingLight> missing(*allocator_);
    if (auto found = maps.FindMissing(missing); !found) {
        return found;
    }

    renderer_virtual_shadows::ViewKeys keys;
    for (const uint32 reader : readers_) {
        (void)keys.Add(renderer_virtual_shadows::KeyOf(views[reader].view.id.slot));
    }

    for (const VirtualShadowMissingLight& light : missing) {
        const RenderLightDesc* const desc =
            lights.Find(RenderLightId{renderer_virtual_shadows::SlotOfKey(light.lightKey)});
        if (desc == nullptr || (light.viewKey != 0 && !keys.Add(light.viewKey))) {
            continue;
        }

        if (auto kept = maps.KeepIdle(light, *desc); !kept) {
            return Result<void>::Failure(kept.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> RendererVirtualShadows::UpdateState(const VirtualShadowBuildInputs& inputs,
                                                 const VirtualShadowMapList& maps,
                                                 VirtualShadowSceneState& state) const noexcept {
    Array<VirtualShadowStateView> views(*allocator_);
    renderer_virtual_shadows::ViewKeys keys;
    for (const uint32 reader : readers_) {
        const RenderViewResult& view = inputs.views[reader];
        const uint64 key = renderer_virtual_shadows::KeyOf(view.view.id.slot);
        (void)keys.Add(key);
        if (auto pushed = views.TryPushBack(VirtualShadowStateView{key, &view}); !pushed) {
            return pushed;
        }
    }

    for (const Light& light : lights_) {
        if (light.view != NoVirtualShadow) {
            views[light.view].worldOffsetShift = light.worldOffsetShift;
        }
    }

    const uint32 activeKeys = keys.count;
    for (uint32 light = 0; light < maps.LightCount(); ++light) {
        if (maps.ViewKey(light) != 0) {
            (void)keys.Add(maps.ViewKey(light));
        }
    }

    VirtualShadowStateInputs current;
    current.scene = inputs.scene;
    current.polyte = inputs.polyte;
    current.casterRows = inputs.casterRows;
    current.views = views.View();
    current.idleViews =
        Span<const uint64>(keys.keys, keys.count).Slice(activeKeys, keys.count - activeKeys);
    current.screens = inputs.views.Slice(0, inputs.screenViews);
    // 지역 광원의 맵에 지형을 그리는 화면이다(BuildDraws의 contextView와 같다).
    if (!inputs.views.IsEmpty()) {
        current.localTerrainLods = inputs.views[0].terrainLods.View();
    }

    current.terrain = inputs.terrain;
    current.terrainPolyte = inputs.terrainPolyte;
    current.materials = inputs.materials;
    current.scheduler = inputs.scheduler;
    return state.Update(current);
}

Result<void> RendererVirtualShadows::CollectInvalidations(WorkerScheduler& scheduler,
                                                          const VirtualShadowSceneState& state,
                                                          VirtualShadowMapList& maps) noexcept {
    Array<VirtualShadowInvalidationLight> lights(*allocator_);
    // 쉬는 광원도 받는다. 다시 보일 때 그동안 바뀐 것이 반영되어 있어야 한다.
    for (uint32 index = 0; index < maps.LightCount(); ++index) {
        VirtualShadowInvalidationLight light{maps.FirstMap(index), maps.MapCount(index)};
        if (maps.ViewKey(index) != 0) {
            light.viewSlot = state.SlotOf(maps.ViewKey(index));
        }

        light.frozen = maps.IsFrozen(index);
        light.redraws = maps.Redraws(index);
        if (auto pushed = lights.TryPushBack(light); !pushed) {
            return pushed;
        }
    }

    Array<uint32> deferred(*allocator_);
    if (auto added = AppendVirtualShadowInvalidations(maps.Maps(), lights.View(), state.Changes(),
                                                      scheduler, invalidations_, deferred);
        !added) {
        return added;
    }

    for (const uint32 light : deferred) {
        maps.Defer(light);
    }

    return Result<void>::Success();
}

Result<void> RendererVirtualShadows::CollectDraws(const VirtualShadowBuildInputs& inputs,
                                                  const VirtualShadowSceneState& state,
                                                  VirtualShadowMapList& maps) noexcept {
    const RenderScene& scene = *inputs.scene;
    const PolyteRowSource& polyte = *inputs.polyte;
    const Span<const RenderViewResult> screens = inputs.views.Slice(0, inputs.screenViews);
    VirtualShadowCasters casters(*allocator_, scene, polyte, state);
    Array<VirtualShadowSurfaceBox> surfaces(*allocator_);
    // 화면마다의 bin 집합이다.
    Array<PolyteBinSet> bins(*allocator_);
    for (usize number = 0; polyte.IsActive() && number < readers_.Size(); ++number) {
        auto made = bins.TryEmplaceBack(*allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto reset = made.Value()->Reset(polyte.Bins()); !reset) {
            return reset;
        }
    }

    const auto distanceViewsOf = [&](const Light& light) noexcept {
        return light.view != NoVirtualShadow ? inputs.views.Slice(readers_[light.view], 1)
                                             : screens;
    };
    VirtualShadowCasterTally total;
    for (uint32 index = 0; index < lights_.Size(); ++index) {
        Light& light = lights_[index];
        VirtualShadowCasterRules rules;
        rules.excludedFlags = renderer_virtual_shadows::ExcludedFlags;
        rules.unbuilt =
            ResolveLightShadowRule(scene.Lights().Desc(light.row), inputs.shadows->unbuilt, true)
                .unbuiltCasters;
        rules.distanceViews = distanceViewsOf(light);
        rules.terrain = inputs.terrain;
        rules.terrainPolyte = inputs.terrainPolyte;
        if (auto collected =
                casters.Collect(maps.Maps().Slice(maps.FirstMap(index), maps.MapCount(index)),
                                rules, inputs.casterRows, *inputs.scheduler);
            !collected) {
            return collected;
        }

        const VirtualShadowCasterTally tally = casters.Tally();
        total.still += tally.still;
        total.offsetByDistance += tally.offsetByDistance;
        total.deforming += tally.deforming;
        total.moving += tally.moving;
        // 늘 변하는 물체는 이번에 그려도 다음 프레임에 낡는다.
        if (casters.HasDeforming()) {
            maps.Defer(index);
        }

        light.chunks = {static_cast<uint32>(polyteChunks_.Size()),
                        static_cast<uint32>(casters.PolyteChunks().Size())};
        if (auto appended = polyteChunks_.TryAppend(casters.PolyteChunks()); !appended) {
            return appended;
        }

        const uint32 contextView = light.view != NoVirtualShadow ? readers_[light.view] : 0u;
        const Span<const RenderViewResult> cameras =
            ShadowInstanceDistanceViews(rules.distanceViews);
        const InstanceLodSelection* const lods = light.view != NoVirtualShadow
                                                     ? &inputs.views[contextView].instanceLods
                                                     : inputs.localLods;
        // 지역 광원의 페이지는 화면마다 새로 받으므로 읽는 화면마다 그린다. 앞 화면이 그린 페이지는
        // GPU가 바로 거른다.
        for (usize number = 0; number < readers_.Size(); ++number) {
            if (((light.readers >> number) & 1u) == 0) {
                continue;
            }

            if (auto added = views_[number]->draws.AddLight(maps, index, contextView, cameras,
                                                            casters, lods);
                !added) {
                return added;
            }

            for (const uint32 row : casters.PolyteRows()) {
                bins[number].Add(polyte.BinsOf(row));
            }
        }
    }

    renderer_virtual_shadows::Report(total);
    // 물체의 배열은 다 자란 뒤에야 자리가 정해진다.
    for (usize number = 0; number < readers_.Size(); ++number) {
        VirtualShadowViewFrame& view = *views_[number];
        for (uint32 index = 0; index < lights_.Size(); ++index) {
            const Light& light = lights_[index];
            if (((light.readers >> number) & 1u) == 0 || light.chunks.count == 0) {
                continue;
            }

            PolyteVirtualShadowLight drawn;
            drawn.light = index;
            drawn.cameras = ShadowInstanceDistanceViews(distanceViewsOf(light));
            drawn.chunks = polyteChunks_.View().Slice(light.chunks.first, light.chunks.count);
            if (auto pushed = view.polyteLights.TryPushBack(drawn); !pushed) {
                return pushed;
            }
        }

        if (polyte.IsActive()) {
            if (auto added = bins[number].AppendTo(polyte.Bins(), view.polyteBins); !added) {
                return added;
            }
        }

        if (auto finished = view.draws.Finish(
                scene, VirtualShadowViewSources{inputs.views, inputs.materials, inputs.particles});
            !finished) {
            return finished;
        }

        if (auto marked = AppendVirtualShadowCoarseMarks(
                maps, static_cast<uint32>(number), inputs.views[view.viewIndex].view, view.marks);
            !marked) {
            return marked;
        }

        // 반투명은 화소가 켜지 못한 칸을 읽는다.
        const RenderViewResult& result = inputs.views[view.viewIndex];
        surfaces.Clear();
        if (auto added = AppendTranslucentShadowBoxes(scene, *inputs.materials, result, surfaces);
            !added) {
            return added;
        }

        if (auto added = AppendVirtualShadowSurfaceCells(
                maps, static_cast<uint32>(number), VirtualShadowScreenOf(result.view, settings_),
                surfaces.View(), view.cells);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RendererVirtualShadows::BuildFrame(const VirtualShadowBuildInputs& inputs,
                                                SceneMaps& entry) noexcept {
    VirtualShadowMapList& maps = entry.maps;
    maps.Begin(settings_);
    entry.pressure.Advance();
    poolBias_ = entry.pressure.Bias();
    Result<void> status = AddLocalLights(inputs, maps);
    if (status) {
        status = AddDirectionalLights(inputs, maps);
    }

    // 읽는 광원이 없는 프레임에는 GPU가 돌지 않아 남길 페이지가 없다.
    if (status && !lights_.IsEmpty()) {
        status = KeepIdleLights(inputs.scene->Lights(), inputs.views, maps);
    }

    if (status) {
        // 화면은 번호의 차례로 그린다.
        maps.SetLastCamera(inputs.views[readers_.Last()].view.cameraLocation);
        status = maps.Finish();
    }

    if (!status || lights_.IsEmpty()) {
        return status;
    }

    while (views_.Size() < readers_.Size()) {
        auto made = UniquePtr<VirtualShadowViewFrame>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto pushed = views_.TryPushBack(Move(made.Value())); !pushed) {
            return pushed;
        }
    }

    for (usize number = 0; number < readers_.Size(); ++number) {
        VirtualShadowViewFrame& view = *views_[number];
        view.viewIndex = readers_[number];
        view.draws.Begin(inputs.views[view.viewIndex].view.cameraLocation);
        view.polyteLights.Clear();
        view.polyteBins.Clear();
        view.marks.Clear();
        view.cells.Clear();
    }

    if (auto updated = UpdateState(inputs, maps, entry.state); !updated) {
        return updated;
    }

    if (auto collected = CollectInvalidations(*inputs.scheduler, entry.state, maps); !collected) {
        return collected;
    }

    if (auto collected = CollectDraws(inputs, entry.state, maps); !collected) {
        return collected;
    }

    maps_ = &maps;
    state_ = &entry.state;
    viewCount_ = readers_.Size();
    return Result<void>::Success();
}

Result<void> RendererVirtualShadows::Build(const VirtualShadowBuildInputs& inputs) noexcept {
    if (readers_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto found = MapsFor(inputs.scene->Id());
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Result<void> built = BuildFrame(inputs, *found.Value());
    if (!built) {
        ClearFrame();
        // 물체의 기억이 그려 둔 것보다 앞섰을 수 있다. 다음 프레임이 모든 페이지를 새로 받는다.
        found.Value()->maps.Reset();
    }

    return built;
}

} // namespace rocks::render
