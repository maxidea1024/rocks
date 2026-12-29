#include <Renderer/RendererRayScenes.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

bool ViewTracesIndirectRays(const ViewDesc& view, const IndirectLightingCaps& caps,
                            const RadiaRayTracingSettings& settings) noexcept {
    const IndirectLightingResolution methods =
        ResolveIndirectLightingMethods(view.post, view.renderPath, caps);
    // 광선 추적을 고른 간접광과 반사는 Radia의 스위치를 보지 않는다.
    if (methods.gi == DynamicGiMethod::RayTraced ||
        methods.reflection == ReflectionMethod::RayTraced) {
        return true;
    }

    if (!settings.enabled) {
        return false;
    }

    // 반사가 아닌 기능은 Radia GI를 그리는 모든 view에 있다. 반사도 화면 probe를 구한 view만
    // 추적한다(RendererGpu::AddRadiaGather).
    const bool everyView = settings.probes || settings.directShadows || settings.radiosity ||
                           settings.worldProbes || settings.translucencyVolume ||
                           settings.shortRangeOcclusion;
    return methods.gi == DynamicGiMethod::Radia &&
           (everyView || (settings.reflections && methods.reflection == ReflectionMethod::Radia));
}

RadiaRayLighting RadiaRayLightingOf(const RadiaRayTracingSettings& settings,
                                    const PostRadiaSettings& view) noexcept {
    switch (view.rayLighting) {
    case RadiaRayLightingMode::SurfaceCache:
        return RadiaRayLighting::SurfaceCache;
    case RadiaRayLightingMode::HitLightingForReflections:
        return RadiaRayLighting::HitLightingForReflections;
    case RadiaRayLightingMode::HitLighting:
        return RadiaRayLighting::HitLighting;
    case RadiaRayLightingMode::Default:
        break;
    }

    return settings.lighting;
}

void UseRayTracedReflections(RadiaRayTracingSettings& settings, PostRadiaSettings& view) noexcept {
    settings.enabled = true;
    settings.reflections = true;
    if (!ReflectionsShadeHits(RadiaRayLightingOf(settings, view))) {
        view.rayLighting = RadiaRayLightingMode::HitLightingForReflections;
    }
}

bool ShadesIndirectHits(const IndirectLightingResolution& methods,
                        const RadiaRayTracingSettings& settings,
                        const PostRadiaSettings& quality) noexcept {
    if (methods.gi == DynamicGiMethod::RayTraced ||
        methods.reflection == ReflectionMethod::RayTraced) {
        return true;
    }

    const RadiaRayLighting lighting = RadiaRayLightingOf(settings, quality);
    const bool probes = ProbesShadeHits(lighting) && (settings.probes || settings.worldProbes);
    const bool reflections = ReflectionsShadeHits(lighting) && settings.reflections &&
                             methods.reflection == ReflectionMethod::Radia;
    return settings.enabled && methods.gi == DynamicGiMethod::Radia && (probes || reflections);
}

namespace {

bool HasView(Span<const ViewId> views, ViewId wanted) noexcept {
    for (const ViewId view : views) {
        if (view == wanted) {
            return true;
        }
    }

    return false;
}

} // namespace

RendererRayScenes::RendererRayScenes(Allocator& allocator) noexcept
    : allocator_(&allocator), geometries_(allocator), opacity_(allocator, geometries_),
      hitBins_(allocator), scenes_(allocator), views_(allocator) {
    SetSettings(settings_);
}

void RendererRayScenes::SetSettings(const RaySceneSettings& settings) noexcept {
    settings_ = settings;
    geometries_.SetTriangleBudget(settings.buildTrianglesPerFrame);
    // 끄면 상한이 0이라 모두 놓는다.
    const uint64 opacityBytes =
        settings.opacity ? uint64{settings.opacityMemoryMegabytes} * 1024u * 1024u : 0u;
    opacity_.SetLimits(opacityBytes, settings.opacityEvaluationsPerFrame);
}

const char* RendererRayScenes::PathTracingBlocker() const noexcept {
    if (!pathTracingEnabled_) {
        return "render.path_tracing.enabled is off";
    }

    if (!caps_.supported) {
        return "the device or the cooked engine shaders have no hardware ray tracing";
    }

    if (!settings_.enabled) {
        return "render.ray_scene.enabled is off";
    }

    if (!caps_.pathTracing) {
        return "the engine shaders have no path tracer (recook the engine shaders)";
    }

    return caps_.hitMaterials ? nullptr
                              : "the project shaders are cooked without "
                                "shaderSettings.rayHitMaterials in the target profile";
}

bool RendererRayScenes::ViewTracesRays(const ViewDesc& view) const noexcept {
    if (view.renderMode == RenderMode::PathTracing) {
        return PathTracingBlocker() == nullptr;
    }

    return CanTrace() && (view.raySceneVisualization != RaySceneVisualization::None ||
                          ViewTracesIndirectRays(view, indirectLightingCaps_, radia_));
}

bool RendererRayScenes::ViewShadesRayHits(const ViewDesc& view) const noexcept {
    if (view.renderMode == RenderMode::PathTracing) {
        return PathTracingBlocker() == nullptr;
    }

    return CanTrace() && caps_.hitMaterials &&
           (ShowsRaySurface(view.raySceneVisualization) ||
            ShadesIndirectHits(
                ResolveIndirectLightingMethods(view.post, view.renderPath, indirectLightingCaps_),
                view.post.radia));
}

void RendererRayScenes::ReportMissingHitMaterials(const ViewDesc& view) noexcept {
    if (!CanTrace() || caps_.hitMaterials) {
        return;
    }

    if (ShowsRaySurface(view.raySceneVisualization) && !hitMaterialsReported_) {
        hitMaterialsReported_ = true;
        Log::Warning(LogRenderer,
                     "Shading materials at ray hits needs the project shaders cooked with "
                     "shaderSettings.rayHitMaterials in the target profile; the view shows "
                     "the scene unchanged (reported once)");
    }

    if (!hitLightingReported_ &&
        render::ShadesIndirectHits(
            ResolveIndirectLightingMethods(view.post, view.renderPath, indirectLightingCaps_),
            radia_, view.post.radia)) {
        hitLightingReported_ = true;
        Log::Warning(LogRenderer,
                     "render.radia.hardware_ray_tracing.lighting_mode {Mode} (or the ray "
                     "lighting mode of the view) needs the project shaders cooked with "
                     "shaderSettings.rayHitMaterials in the target profile; "
                     "the surface cache lights the ray hits instead (reported once)",
                     static_cast<uint32>(RadiaRayLightingOf(radia_, view.post.radia)));
    }
}

Result<void> RendererRayScenes::Update(const RenderScene& scene, const GpuScene& gpuScene,
                                       const RenderMeshTable& meshes,
                                       const RenderMaterialTable& materials,
                                       Span<const ViewDesc> views,
                                       Span<const RayTerrainViewLods> terrainLods, uint64 frame,
                                       Span<const ViewId> shadowViews,
                                       Span<RenderMeshPrepareRequest> meshPrepares) noexcept {
    views_.Clear();
    bool shadesHits = false;
    for (const ViewDesc& view : views) {
        shadesHits = shadesHits || ViewShadesRayHits(view);
        if (view.raySceneVisualization != RaySceneVisualization::None && !caps_.supported &&
            !unsupportedReported_) {
            unsupportedReported_ = true;
            Log::Warning(LogRenderer,
                         "Ray scene visualization needs a device with ray queries and shaders "
                         "cooked for them; the view shows the scene unchanged (reported once)");
        }

        ReportMissingHitMaterials(view);
        if (ViewTracesRays(view) || (CanTrace() && HasView(shadowViews, view.id))) {
            RaySceneViewDesc traced;
            traced.view = view.id;
            traced.origin = view.cameraLocation;
            traced.pathTraced = view.renderMode == RenderMode::PathTracing;
            traced.showVirtualTexturePrimitives = view.showVirtualTexturePrimitives;
            for (const RayTerrainViewLods& entry : terrainLods) {
                if (entry.view == view.id) {
                    traced.terrainLods = entry.lods;
                    traced.terrainLodBlock = entry.block;
                    break;
                }
            }

            if (auto pushed = views_.TryPushBack(traced); !pushed) {
                return pushed;
            }
        }
    }

    if (!views.IsEmpty() && views_.IsEmpty()) {
        for (RenderMeshPrepareRequest& request : meshPrepares) {
            request.source->Finish();
        }
    }

    if (!views_.IsEmpty()) {
        lastRequestFrame_ = frame;
        active_ = true;
    } else if (active_ && (!CanTrace() || frame > lastRequestFrame_ + RaySceneKeepFrames)) {
        Release();
    }

    if (!active_) {
        return Result<void>::Success();
    }

    auto instances = FindOrCreate(scene.Id());
    if (!instances) {
        return Result<void>::Failure(instances.Error());
    }

    geometries_.BeginRequests(frame);
    opacity_.BeginRequests(frame);
    hitBins_.BeginRequests(frame);
    if (auto updated = instances.Value()->Update(scene, gpuScene, meshes, materials, geometries_,
                                                 opacity_, views_.View(), settings_, frame,
                                                 shadesHits ? &hitBins_ : nullptr);
        !updated) {
        return updated;
    }

    if (!views_.IsEmpty()) {
        instances.Value()->JudgeMeshPrepares(scene, meshes, materials, geometries_, opacity_,
                                             views_.View(), settings_, frame, meshPrepares);
    }

    return Result<void>::Success();
}

void RendererRayScenes::RemoveScene(RenderSceneId scene) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->id == scene) {
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

RaySceneInstances* RendererRayScenes::FindScene(RenderSceneId scene) noexcept {
    return const_cast<RaySceneInstances*>(
        static_cast<const RendererRayScenes*>(this)->FindScene(scene));
}

const RaySceneInstances* RendererRayScenes::FindScene(RenderSceneId scene) const noexcept {
    for (const UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->id == scene) {
            return &entry->instances;
        }
    }

    return nullptr;
}

void RendererRayScenes::Release() noexcept {
    scenes_.Clear();
    opacity_.Clear();
    hitBins_.Clear();
    geometries_.Clear();
    active_ = false;
}

Result<RaySceneInstances*> RendererRayScenes::FindOrCreate(RenderSceneId scene) noexcept {
    using Out = Result<RaySceneInstances*>;
    if (RaySceneInstances* found = FindScene(scene); found != nullptr) {
        return Out::Success(found);
    }

    auto made = UniquePtr<SceneEntry>::TryMake(*allocator_, *allocator_, scene);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto pushed = scenes_.TryPushBack(Move(made.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(&scenes_.Last()->instances);
}

} // namespace rocks::render
