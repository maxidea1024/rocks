#include <Renderer/RendererDistanceFields.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

RendererDistanceFields::RendererDistanceFields(Allocator& allocator) noexcept
    : allocator_(&allocator), streaming_(allocator), scenes_(allocator), viewRanges_(allocator) {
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
    const bool requested = settings_.enabled && settings_.keepScene;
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
    return entry.Value()->objects.Update(scene, gpuScene, streaming_, input);
}

void RendererDistanceFields::Release() noexcept {
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        entry->objects.Clear(streaming_);
    }

    scenes_.Clear();
    streaming_.Reset();
    active_ = false;
}

void RendererDistanceFields::RemoveScene(RenderSceneId scene) noexcept {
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
