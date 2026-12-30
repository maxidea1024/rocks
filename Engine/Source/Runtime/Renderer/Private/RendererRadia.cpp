#include <Renderer/RendererRadia.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Renderer/GlobalDistanceFieldClipmaps.h>
#include <Renderer/RendererDistanceFields.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RenderScene.h>

namespace rocks::render {

namespace {

constexpr float RadiaMinSurfaceCacheResolution = 0.5f;

} // namespace

Result<void> RendererRadia::Update(const RenderScene& scene, const RenderMaterialTable& materials,
                                   RendererDistanceFields& distanceFields,
                                   Span<const ViewDesc> views, uint64 frame) noexcept {
    bool requested = settings_.keepScene;
    for (const ViewDesc& view : views) {
        requested = requested || ViewUsesRadia(view, indirectLightingCaps_);
    }

    if (requested && !supported_ && !unsupportedReported_) {
        unsupportedReported_ = true;
        Log::Warning(LogRenderer, "Radia needs a device that can build the global distance field "
                                  "and write R11G11B10 textures from compute shaders; the scene "
                                  "has no surface cache (reported once)");
    }

    if (requested && supported_) {
        lastRequestFrame_ = frame;
        active_ = true;
    } else if (active_ && (!supported_ || frame > lastRequestFrame_ + RadiaKeepFrames)) {
        scenes_.Clear();
        active_ = false;
    }

    if (!active_) {
        return Result<void>::Success();
    }

    auto radia = FindOrCreate(scene.Id());
    if (!radia) {
        return Result<void>::Failure(radia.Error());
    }

    RadiaSceneInput input;
    bool foundRadiaView = false;
    views_.Clear();
    for (const ViewDesc& view : views) {
        // 전역 거리장이 담는 곳까지 카드를 둔다.
        const GlobalDistanceFieldLayout layout = MakeGlobalDistanceFieldLayout(
            distanceFields.Settings().global, distanceFields.GlobalViewDistance(view));
        const GlobalDistanceFieldViewState* field =
            distanceFields.FindGlobalView(scene.Id(), view.id);
        RadiaSceneView out;
        out.origin = field != nullptr ? field->clipmaps.PushedOrigin(view.cameraLocation)
                                      : view.cameraLocation;
        out.maxDistance =
            layout.Extent(layout.clipmapCount - 1) + static_cast<double>(settings_.captureMargin);
        out.orthographic = view.projection == ViewProjection::Orthographic;
        if (!out.origin.IsFinite()) {
            continue;
        }

        if (ViewUsesRadia(view, indirectLightingCaps_)) {
            out.detail = view.post.radia.sceneDetail;
            if (!foundRadiaView) {
                foundRadiaView = true;
                resolution_ = math::Clamp(view.post.radia.surfaceCacheResolution,
                                          RadiaMinSurfaceCacheResolution, 1.0f);
            }
        }

        if (auto pushed = views_.TryPushBack(out); !pushed) {
            return pushed;
        }
    }

    terrains_.Clear();
    if (const TerrainFieldScene* fields = distanceFields.FindTerrains(scene.Id());
        fields != nullptr) {
        if (auto built = BuildRadiaTerrains(*fields, scene.Terrains(), materials, terrains_);
            !built) {
            return built;
        }
    }

    input.terrains = terrains_.View();
    input.resolution = resolution_;
    input.views = views_.View();
    input.settings = settings_;
    input.frame = frame;
    return radia.Value()->Update(scene, meshes_, input);
}

void RendererRadia::RemoveScene(RenderSceneId scene) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->id == scene) {
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

RadiaScene* RendererRadia::FindScene(RenderSceneId scene) noexcept {
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->id == scene) {
            return &entry->radia;
        }
    }

    return nullptr;
}

const RadiaScene* RendererRadia::FindScene(RenderSceneId scene) const noexcept {
    for (const UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->id == scene) {
            return &entry->radia;
        }
    }

    return nullptr;
}

Result<RadiaScene*> RendererRadia::FindOrCreate(RenderSceneId scene) noexcept {
    if (RadiaScene* found = FindScene(scene); found != nullptr) {
        return Result<RadiaScene*>::Success(found);
    }

    auto made = UniquePtr<SceneEntry>::TryMake(*allocator_, *allocator_, scene);
    if (!made) {
        return Result<RadiaScene*>::Failure(made.Error());
    }

    if (auto pushed = scenes_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<RadiaScene*>::Failure(pushed.Error());
    }

    return Result<RadiaScene*>::Success(&scenes_.Last()->radia);
}

} // namespace rocks::render
