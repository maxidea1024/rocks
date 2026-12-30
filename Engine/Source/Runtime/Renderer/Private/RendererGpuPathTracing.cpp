#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PathTracingGlassEnergy.h>
#include <Renderer/PathTracingGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>

#include "OwnedBuffer.h"
#include "RendererGpuPathTracingClouds.h"
#include "RendererGpuRayDecals.h"
#include "RendererGpuRayHit.h"
#include "TextureContents.h"

// 경로 추적 view의 누적과 합성이다(Docs/Design/RayScene 10장).
namespace rocks::render {

namespace {

constexpr char PathTracingImageLabel[] = "Path tracing image";

// 첫 표본 뒤에 이어 쓰는 버퍼들의 handle이다. 첫 표본이면 모두 null이다.
struct KeptPathTracingBuffers {
    RenderHandle medium;
    RenderHandle skyTable;
    RenderHandle cloudMap;
};

// 이력의 버퍼를 읽는다. 없으면 null이다.
Result<GraphBuffer> ImportKeptBuffer(RenderGraph& graph, RenderHandle handle,
                                     const char* name) noexcept {
    return handle.IsNull() ? Result<GraphBuffer>::Success(GraphBuffer{})
                           : graph.ImportBuffer(handle, name);
}

// 전부터 쓰던 kept가 있으면 그대로 두고, 없으면 이번에 만든 made를 넘긴다. 넘긴 handle은
// exported에도 적는다.
Result<RenderHandle> KeepBuffer(RenderGraph& graph, RenderHandle kept, GraphBuffer made,
                                RenderHandle& exported) noexcept {
    if (!kept.IsNull() || made.IsNull()) {
        return Result<RenderHandle>::Success(kept);
    }

    auto handle = graph.ExportBuffer(made, graphics::ResourceAccess::SrvCompute);
    if (handle) {
        exported = handle.Value();
    }

    return handle;
}

// 이력에 담는 그림 하나다. 끈 그림의 texture나 handle은 null이다.
struct PathTracingImage {
    GraphTexture* texture;
    RenderHandle* handle;
    const char* name;
    uint32 mips = 1;
};

// 이번 그림을 다음 프레임에 넘긴다.
Result<void> RecordPathTracing(const SceneGpuFrame& frame, ViewId view,
                               const PathTracingAccumulation& accumulation,
                               PathTracingTargets& traced, const KeptPathTracingBuffers& kept,
                               PathTracingHistoryList& list) noexcept {
    PathTracingHistory history;
    history.view = view;
    history.accumulation = accumulation;
    history.skyLevels = traced.skyLevels;
    ErrorCode error = ErrorCode::None;
    const PathTracingImage images[] = {
        {&traced.color, &history.color, "PathTracingColor"},
        {&traced.background, &history.background, "PathTracingBackground"},
        {&traced.stats, &history.stats, "PathTracingStats"},
        {&traced.albedo, &history.albedo, "PathTracingAlbedo"},
        {&traced.normal, &history.normal, "PathTracingNormal"}};
    for (const PathTracingImage& image : images) {
        if (error != ErrorCode::None || image.texture->IsNull()) {
            continue;
        }

        auto exported = frame.graph.ExportTexture(*image.texture);
        *image.handle = exported ? exported.Value() : RenderHandle{};
        error = exported ? ErrorCode::None : exported.Error();
    }

    KeptPathTracingBuffers made;
    if (error == ErrorCode::None) {
        auto medium = KeepBuffer(frame.graph, kept.medium, traced.medium, made.medium);
        history.medium = medium ? medium.Value() : RenderHandle{};
        error = medium ? ErrorCode::None : medium.Error();
    }

    if (error == ErrorCode::None) {
        auto table = KeepBuffer(frame.graph, kept.skyTable, traced.skyTable, made.skyTable);
        history.skyTable = table ? table.Value() : RenderHandle{};
        error = table ? ErrorCode::None : table.Error();
    }

    if (error == ErrorCode::None) {
        auto map = KeepBuffer(frame.graph, kept.cloudMap, traced.cloudMap, made.cloudMap);
        history.cloudMap = map ? map.Value() : RenderHandle{};
        error = map ? ErrorCode::None : map.Error();
    }

    auto recorded = error == ErrorCode::None ? list.Record(history, frame.retired)
                                             : Result<void>::Failure(error);
    if (!recorded) {
        for (const PathTracingImage& image : images) {
            HandBackResource(*image.handle, frame.retired, PathTracingImageLabel);
        }

        HandBackResource(made.medium, frame.retired, PathTracingImageLabel);
        HandBackResource(made.skyTable, frame.retired, PathTracingImageLabel);
        HandBackResource(made.cloudMap, frame.retired, PathTracingImageLabel);
    }

    return recorded;
}

// 이력의 그림과 버퍼를 이번 그래프로 가져온다. renderSize는 이력을 만든 그림의 크기다.
Result<void> ImportPathTracing(RenderGraph& graph, PathTracingHistory& history, IntVec2 renderSize,
                               PathTracingTargets& image) noexcept {
    const PathTracingImage images[] = {
        {&image.color, &history.color, "PathTracingPreviousColor"},
        {&image.background, &history.background, "PathTracingPreviousBackground"},
        {&image.stats, &history.stats, "PathTracingPreviousStats",
         PathTracingStatsMips(renderSize)},
        {&image.albedo, &history.albedo, "PathTracingPreviousAlbedo"},
        {&image.normal, &history.normal, "PathTracingPreviousNormal"}};
    for (const PathTracingImage& previous : images) {
        if (previous.handle->IsNull()) {
            continue;
        }

        GraphImportOptions options;
        options.mipLevels = previous.mips;
        auto imported = graph.ImportTexture(*previous.handle, previous.name, options);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        *previous.texture = imported.Value();
    }

    auto medium = ImportKeptBuffer(graph, history.medium, "PathTracingPreviousMedium");
    auto skyTable = ImportKeptBuffer(graph, history.skyTable, "PathTracingPreviousSkyTable");
    auto cloudMap = ImportKeptBuffer(graph, history.cloudMap, "PathTracingPreviousCloudMap");
    if (!medium || !skyTable || !cloudMap) {
        return Result<void>::Failure(!medium     ? medium.Error()
                                     : !skyTable ? skyTable.Error()
                                                 : cloudMap.Error());
    }

    image.medium = medium.Value();
    image.skyTable = skyTable.Value();
    image.cloudMap = cloudMap.Value();
    image.skyLevels = history.skyLevels;
    return Result<void>::Success();
}

} // namespace

uint64
RendererGpu::PathTracingVoxelGridContents(const SceneGpuFrame& frame,
                                          const HeterogeneousVolumeVoxelGrid& grid) noexcept {
    uint64 contents = HeterogeneousVolumeVoxelGridContents(grid);
    for (const HeterogeneousVolumeViewItem& item : grid.volumes) {
        const MaterialGpu* const material = PrepareMaterial(frame.device, item.material);
        const bool ready = material != nullptr && material->hasHeterogeneousVolume &&
                           material->hasHeterogeneousVolumeGridRasterize;
        contents = HashCombine(contents, ready ? 1u : 0u);
        if (ready) {
            contents = HashCombine(
                contents, TextureContents(frame.device, frame.handles, material->textures.View()));
        }
    }

    return contents;
}

uint64 RendererGpu::PathTracingLightFunctionContents(const SceneGpuFrame& frame) noexcept {
    // 칸의 차례는 광원과 모든 view의 거리로 정해진다. 다른 view가 움직여 차례만 바뀐 것은 그림을
    // 바꾸지 않으므로 더해서 섞는다.
    uint64 contents = 0;
    for (const RenderMaterialId id : renderer_->LightFunctionSlots()) {
        const MaterialGpu* const material = PrepareMaterial(frame.device, id);
        uint64 state = 0;
        if (material != nullptr && material->hasLightFunction) {
            state = HashCombine(
                1u, TextureContents(frame.device, frame.handles, material->textures.View()));
        }

        contents += HashCombine(uint64{id.slot.index} << 32 | id.slot.generation, state);
    }

    return contents;
}

Result<void> RendererGpu::AddPathTracingVoxelGrid(const SceneGpuFrame& frame,
                                                  const RenderViewResult& view,
                                                  const RayHitContext& context,
                                                  PathTracingInputs& inputs) noexcept {
    inputs.volumes.heterogeneous = false;
    if (view.pathTracingGrid.IsEmpty() || systemTextures_.blueNoise.IsNull()) {
        return Result<void>::Success();
    }

    auto blueNoise = ImportTextureOnce(frame.device, frame.handles, frame.graph,
                                       context.importedTextures, systemTextures_.blueNoise);
    if (!blueNoise) {
        return Result<void>::Failure(blueNoise.Error());
    }

    // 프레임 번호를 쓰지 않는다. 같은 장면은 같은 그림이다.
    HeterogeneousVolumeVoxelGridResources grid;
    if (auto built = AddHeterogeneousVolumeVoxelGridPasses(
            frame.device, frame.handles, frame.graph, frame.cache, context.importedTextures, view,
            context.parameters, *inputs.bindings, blueNoise.Value(), view.pathTracingGrid,
            inputs.sample, grid);
        !built) {
        return built;
    }

    inputs.volumes.heterogeneous = !grid.top.IsNull();
    inputs.grid = PathTracingVoxelGrid{grid.top,        grid.indirection, grid.majorant,
                                       grid.extinction, grid.scattering,  grid.emission};
    return Result<void>::Success();
}

Result<PathTracingFrame>
RendererGpu::PathTracingFrameOf(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                                RenderSceneId scene, const RenderViewResult& view,
                                const RayHitContext& context, const RaySceneBinding& rays,
                                const PathTracingClouds* clouds) noexcept {
    RayHitPasses surfaces(*this, scene, context);
    auto readiness = surfaces.Contents(frame, view.view.id);
    if (!readiness) {
        return Result<PathTracingFrame>::Failure(readiness.Error());
    }

    PathTracingFrame state;
    state.sceneInvalidation = renderer_->PathTracingInvalidation();
    state.cameraLocation = rays.origin;
    state.translatedWorldToView = view.view.translatedWorldToView;
    state.viewToClipNoJitter = view.view.viewToClipNoJitter;
    state.viewRectMin = view.view.viewRectMin;
    state.renderSize = view.view.renderSize;
    state.settings = PathTracingSettingsOf(view.view.post, renderer_->PathTracing());
    state.settings.lens = PathTracingLensOf(view.view);
    bool volumeHoldout = false;
    for (const HeterogeneousVolumeViewItem& volume : view.pathTracingGrid.volumes) {
        volumeHoldout = volumeHoldout || volume.desc.holdout;
    }

    state.settings.holdout = PathTracingHoldoutOf(view.constants.viewFlags, volumeHoldout);
    const uint64 surfaceContents = HashCombine(readiness.Value(), context.decals->Contents(frame));
    const uint64 cloudContents = clouds != nullptr ? HashCombine(clouds->Contents(frame), 1u) : 0u;
    const uint64 volumeContents = HashCombine(
        HashCombine(PathTracingVoxelGridContents(frame, view.pathTracingGrid), cloudContents),
        buffers.skyCaptureSerial);
    const uint64 lightContents = PathTracingLightFunctionContents(frame);
    state.contents = HashCombine(HashCombine(rays.contents, surfaceContents),
                                 HashCombine(volumeContents, lightContents));
    state.cut = view.historyReset;
    return Result<PathTracingFrame>::Success(state);
}

Result<void> RendererGpu::SetPathTracingDenoiser(UniquePtr<PathTracingDenoiser> denoiser) noexcept {
    if (denoiser == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (pathTracingDenoiser_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyRegistered);
    }

    pathTracingDenoiser_ = Move(denoiser);
    return Result<void>::Success();
}

Result<GraphTexture> RendererGpu::DenoisePathTracing(const SceneGpuFrame& frame,
                                                     SceneBuffers& buffers, const RenderView& view,
                                                     const PathTracingTargets& image) noexcept {
    using Out = Result<GraphTexture>;
    PathTracingHistory* const history = buffers.pathTracingHistory.Find(view.id);
    const bool wanted = pathTracingDenoiser_ != nullptr && history != nullptr &&
                        PathTracingDenoiserEnabled(view.post, renderer_->PathTracing()) &&
                        !image.albedo.IsNull() && !history->denoiseFailed;
    const bool finished = wanted && history->accumulation.sampleIndex >=
                                        history->accumulation.last.settings.samplesPerPixel;
    if (!finished) {
        return Out::Success(GraphTexture{});
    }

    if (!history->denoised.IsNull()) {
        return frame.graph.ImportTexture(history->denoised, "PathTracingDenoised");
    }

    auto denoised = AddPathTracingDenoise(frame, *pathTracingDenoiser_, image, view.renderSize);
    if (!denoised) {
        history->denoiseFailed = true;
        if (!pathTracingDenoiserReported_) {
            pathTracingDenoiserReported_ = true;
            Log::Error(LogRenderer,
                       "The path tracing denoiser failed: {Error}; the image keeps its noise",
                       ErrorCodeName(denoised.Error()));
        }

        return Out::Success(GraphTexture{});
    }

    auto exported = frame.graph.ExportTexture(denoised.Value());
    if (!exported) {
        return Out::Failure(exported.Error());
    }

    history->denoised = exported.Value();
    return denoised;
}

Result<void> RendererGpu::AddPathTracing(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                         RenderSceneId scene, const RenderViewResult& view,
                                         const RayHitContext& context, PathTracingInputs& inputs,
                                         PathTracingCompositeInputs& composite) noexcept {
    // BLAS나 셰이더가 아직 없는 프레임은 하늘만 보인다.
    const RaySceneBinding* const rays = rayScenes_.FindBinding(scene, view.view.id);
    if (rays == nullptr || !pathTracing_.IsOpen()) {
        return Result<void>::Success();
    }

    if (auto planned = context.decals->Plan(frame, context); !planned) {
        return planned;
    }

    PathTracingClouds clouds(*this, view, context);
    auto cloudsReady = clouds.Prepare(frame);
    if (!cloudsReady) {
        return Result<void>::Failure(cloudsReady.Error());
    }

    auto state = PathTracingFrameOf(frame, buffers, scene, view, context, *rays,
                                    cloudsReady.Value() ? &clouds : nullptr);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    PathTracingHistory* const history = buffers.pathTracingHistory.Find(view.view.id);
    PathTracingAccumulation accumulation;
    if (history != nullptr) {
        accumulation = history->accumulation;
    }

    inputs.scene = *rays;
    inputs.settings = state.Value().settings;
    inputs.renderSize = view.view.renderSize;
    inputs.skyCubeSize = renderer_->SkyLight().present ? buffers.skyCubeSize : 0u;
    inputs.skyVolumetricScattering = renderer_->SkyLight().desc.volumetricScatteringIntensity;
    inputs.volumes = view.pathTracingVolumes;
    inputs.volumes.clouds = cloudsReady.Value();
    inputs.clouds = cloudsReady.Value() ? &clouds : nullptr;
    if (PathTracingNeedsGlassEnergy(inputs.settings, inputs.scene)) {
        if (pathTracingGlassEnergy_.IsEmpty()) {
            if (auto sized = pathTracingGlassEnergy_.TryResize(PathGlassEnergyTexels); !sized) {
                return sized;
            }

            BuildPathGlassEnergy(pathTracingGlassEnergy_.View());
        }

        inputs.glassEnergy = pathTracingGlassEnergy_.View();
    }

    inputs.sample = AdvancePathTracingAccumulation(accumulation, state.Value());
    PathTracingTargets image;
    KeptPathTracingBuffers kept;
    if (inputs.sample != 0) {
        // 표본이 있었다면 이력도 있다.
        kept = KeptPathTracingBuffers{history->medium, history->skyTable, history->cloudMap};
        if (auto imported = ImportPathTracing(frame.graph, *history, inputs.renderSize, image);
            !imported) {
            return imported;
        }
    }

    // 잡음 제거를 끈 view도 안내 그림은 쌓는다. 다 쌓은 뒤에 켤 수 있다.
    inputs.guides =
        pathTracingDenoiser_ != nullptr && (inputs.sample == 0 || !image.albedo.IsNull());
    if (inputs.sample < inputs.settings.samplesPerPixel) {
        inputs.historyColor = image.color;
        inputs.historyBackground = image.background;
        inputs.historyStats = image.stats;
        inputs.historyAlbedo = image.albedo;
        inputs.historyNormal = image.normal;
        inputs.historyMedium = image.medium;
        inputs.historySkyTable = image.skyTable;
        inputs.historySkyLevels = image.skyLevels;
        inputs.historyCloudMap = image.cloudMap;
        if (auto grid = AddPathTracingVoxelGrid(frame, view, context, inputs); !grid) {
            return grid;
        }

        auto traced = AddPathTracingPasses(frame, pathTracing_, inputs);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        image = traced.Value();
        if (auto recorded = RecordPathTracing(frame, view.view.id, accumulation, image, kept,
                                              buffers.pathTracingHistory);
            !recorded) {
            return recorded;
        }
    } else {
        history->accumulation = accumulation;
    }

    auto denoised = DenoisePathTracing(frame, buffers, view.view, image);
    if (!denoised) {
        return Result<void>::Failure(denoised.Error());
    }

    composite.bindings = inputs.bindings;
    composite.traced = image;
    composite.denoised = denoised.Value();
    composite.viewRectMin = view.view.viewRectMin;
    composite.renderSize = view.view.renderSize;
    return AddPathTracingCompositePass(frame, pathTracing_, composite);
}

} // namespace rocks::render
