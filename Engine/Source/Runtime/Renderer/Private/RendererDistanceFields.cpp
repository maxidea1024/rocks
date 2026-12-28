#include <Renderer/RendererDistanceFields.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererRadia.h>

namespace rocks::render {

RendererDistanceFields::RendererDistanceFields(Allocator& allocator) noexcept
    : allocator_(&allocator), streaming_(allocator), scenes_(allocator), viewRanges_(allocator),
      globalViews_(allocator) {
}

void RendererDistanceFields::SetSettings(const DistanceFieldSettings& settings) noexcept {
    settings_ = settings;
    MeshDistanceFieldStreamingSettings streaming;
    streaming.atlasMaxDepth = settings.atlasMaxDepth;
    streaming.uploadLimitBytes = settings.uploadLimitBytes;
    streaming.forceMips = settings.forceMips;
    streaming_.SetSettings(streaming);
}

void RendererDistanceFields::SetCaps(const DistanceFieldCaps& caps) noexcept {
    caps_ = caps;
    streaming_.SetAtlasDepthLimit(caps.atlasDepthLimit);
}

Result<void> RendererDistanceFields::Update(const RenderScene& scene, const GpuScene& gpuScene,
                                            Span<const ViewDesc> views, uint64 frame) noexcept {
    const bool requested = WantsScene(views);
    if (requested && !caps_.supported && !unsupportedReported_) {
        unsupportedReported_ = true;
        Log::Warning(LogRenderer,
                     "Distance fields need a device with writable, filterable R8 3D textures; the "
                     "scene has no distance fields (reported once)");
    }

    if (requested && caps_.supported) {
        lastRequestFrame_ = frame;
        active_ = true;
    } else if (active_ && (!settings_.enabled || !caps_.supported ||
                           frame > lastRequestFrame_ + DistanceFieldKeepFrames)) {
        Release();
    }

    streaming_.CollectReleased();
    if (!active_) {
        return Result<void>::Success();
    }

    auto entry = FindOrCreate(scene.Id());
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    viewRanges_.Clear();
    for (const ViewDesc& view : views) {
        DistanceFieldViewRange range;
        range.origin = view.cameraLocation;
        if (auto pushed = viewRanges_.TryPushBack(range); !pushed) {
            return pushed;
        }
    }

    DistanceFieldSceneInput input;
    input.views = viewRanges_.View();
    input.surfaceExpand = settings_.surfaceExpand;
    if (auto updated = entry.Value()->objects.Update(scene, gpuScene, streaming_, input);
        !updated) {
        return updated;
    }

    TerrainFieldInput terrains;
    terrains.enabled = settings_.global.terrain;
    terrains.thickness = settings_.global.terrainThickness;
    if (auto updated = entry.Value()->terrains.Update(scene.Terrains(), terrains); !updated) {
        return updated;
    }

    return UpdateGlobalViews(*entry.Value(), views, frame);
}

double RendererDistanceFields::GlobalViewDistance(const ViewDesc& view) const noexcept {
    return ViewUsesRadia(view, indirectLightingCaps_)
               ? static_cast<double>(math::Max(view.post.radia.sceneViewDistance, 1.0f))
               : DefaultGlobalDistanceFieldViewDistance;
}

bool RendererDistanceFields::WantsGlobalField(const ViewDesc& view) const noexcept {
    return settings_.enabled &&
           (settings_.global.keep || ViewUsesRadia(view, indirectLightingCaps_) ||
            view.distanceFieldVisualization == DistanceFieldVisualization::Global);
}

bool RendererDistanceFields::WantsScene(Span<const ViewDesc> views) const noexcept {
    if (!settings_.enabled) {
        return false;
    }

    if (settings_.keepScene) {
        return true;
    }

    for (const ViewDesc& view : views) {
        if (WantsGlobalField(view) ||
            view.distanceFieldVisualization == DistanceFieldVisualization::Mesh) {
            return true;
        }
    }

    return false;
}

Result<void> RendererDistanceFields::UpdateGlobalViews(const SceneEntry& entry,
                                                       Span<const ViewDesc> views,
                                                       uint64 frame) noexcept {
    const RenderSceneId scene = entry.id;
    const DistanceFieldScene& objects = entry.objects;
    bool wanted = false;
    for (const ViewDesc& view : views) {
        wanted = wanted || WantsGlobalField(view);
    }

    if (wanted && !caps_.global && !globalUnsupportedReported_) {
        globalUnsupportedReported_ = true;
        Log::Warning(LogRenderer,
                     "The global distance field needs a device that can read R8 3D textures "
                     "through writable views; the views have no global distance field (reported "
                     "once)");
    }

    for (usize index = globalViews_.Size(); index-- > 0;) {
        if (!settings_.enabled || !caps_.global ||
            frame > globalViews_[index]->updatedFrame + DistanceFieldKeepFrames) {
            (void)globalViews_.TryRemoveAt(index);
        }
    }

    // 그리지 않는 view의 clipmap에도 바뀐 자리를 쌓는다.
    GlobalDistanceFieldChanges changes;
    changes.staticBounds = objects.ModifiedStaticBounds();
    changes.movingBounds = objects.ModifiedMovingBounds();
    changes.all = objects.EverythingChanged();
    if (settings_.global.recompositeStreamed) {
        changes.refinedStaticBounds = objects.RefinedStaticBounds();
        changes.refinedMovingBounds = objects.RefinedMovingBounds();
        changes.refinedAll = objects.RefinedEverything();
    }

    // 지형은 움직이지 않는 층에만 든다.
    GlobalDistanceFieldChanges terrainChanges;
    terrainChanges.staticBounds = entry.terrains.ModifiedBounds();
    terrainChanges.all = entry.terrains.EverythingChanged();
    for (const UniquePtr<GlobalDistanceFieldViewState>& state : globalViews_) {
        if (state->scene == scene) {
            state->clipmaps.AddChanges(changes);
            state->clipmaps.AddChanges(terrainChanges);
        }
    }

    if (!wanted || !caps_.global) {
        return Result<void>::Success();
    }

    for (const ViewDesc& view : views) {
        if (!WantsGlobalField(view)) {
            continue;
        }

        GlobalDistanceFieldViewState* state = FindGlobalView(scene, view.id);
        if (state == nullptr) {
            auto made = UniquePtr<GlobalDistanceFieldViewState>::TryMake(*allocator_, *allocator_,
                                                                         scene, view.id);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (auto pushed = globalViews_.TryPushBack(Move(made.Value())); !pushed) {
                return pushed;
            }

            state = globalViews_.Last().Get();
        }

        GlobalDistanceFieldView input;
        input.origin = view.cameraLocation;
        input.deltaSeconds = view.deltaTime;
        input.cut = view.cut;
        const bool usesRadia = ViewUsesRadia(view, indirectLightingCaps_);
        input.viewDistance = GlobalViewDistance(view);
        input.detail = usesRadia ? static_cast<double>(view.post.radia.sceneDetail) : 1.0;
        input.objectGrid = settings_.global.keepObjectGrid || usesRadia;
        state->cameraLocation = view.cameraLocation;
        state->updatedFrame = frame;
        if (auto updated = state->clipmaps.Update(settings_.global, input); !updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

GlobalDistanceFieldViewState* RendererDistanceFields::FindGlobalView(RenderSceneId scene,
                                                                     ViewId view) noexcept {
    for (const UniquePtr<GlobalDistanceFieldViewState>& state : globalViews_) {
        if (state->scene == scene && state->view == view) {
            return state.Get();
        }
    }

    return nullptr;
}

void RendererDistanceFields::Release() noexcept {
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        entry->objects.Clear(streaming_);
    }

    scenes_.Clear();
    globalViews_.Clear();
    streaming_.Reset();
    active_ = false;
}

void RendererDistanceFields::RemoveScene(RenderSceneId scene) noexcept {
    for (usize index = globalViews_.Size(); index-- > 0;) {
        if (globalViews_[index]->scene == scene) {
            (void)globalViews_.TryRemoveAt(index);
        }
    }

    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->id == scene) {
            scenes_[index]->objects.Clear(streaming_);
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

DistanceFieldScene* RendererDistanceFields::FindScene(RenderSceneId scene) noexcept {
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->id == scene) {
            return &entry->objects;
        }
    }

    return nullptr;
}

const DistanceFieldScene* RendererDistanceFields::FindScene(RenderSceneId scene) const noexcept {
    for (const UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->id == scene) {
            return &entry->objects;
        }
    }

    return nullptr;
}

TerrainFieldScene* RendererDistanceFields::FindTerrains(RenderSceneId scene) noexcept {
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->id == scene) {
            return &entry->terrains;
        }
    }

    return nullptr;
}

const TerrainFieldScene* RendererDistanceFields::FindTerrains(RenderSceneId scene) const noexcept {
    for (const UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->id == scene) {
            return &entry->terrains;
        }
    }

    return nullptr;
}

bool RendererDistanceFields::HasTerrains() const noexcept {
    for (const UniquePtr<SceneEntry>& entry : scenes_) {
        if (!entry->terrains.Entries().IsEmpty() || entry->terrains.WaitingCount() != 0) {
            return true;
        }
    }

    return false;
}

Result<RendererDistanceFields::SceneEntry*>
RendererDistanceFields::FindOrCreate(RenderSceneId scene) noexcept {
    using Out = Result<SceneEntry*>;
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->id == scene) {
            return Out::Success(entry.Get());
        }
    }

    auto made = UniquePtr<SceneEntry>::TryMake(*allocator_, *allocator_, scene);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto pushed = scenes_.TryPushBack(Move(made.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(scenes_.Last().Get());
}

} // namespace rocks::render
