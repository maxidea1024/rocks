#include <Renderer/RuntimeVirtualTextureGpu.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureStatisticsText.h>

// 렌더러가 쓰는 런타임 가상 텍스처의 한 프레임이다(Docs/Design/VirtualTexture 6.7절).
namespace rocks::render {

RuntimeVirtualTextureGpu::RuntimeVirtualTextureGpu(Allocator& allocator) noexcept
    : textures_(allocator), pages_(allocator), runtimeTextures_(allocator, *this),
      paints_(allocator), waits_(allocator), drawn_(allocator), failingScenes_(allocator) {
}

Result<void> RuntimeVirtualTextureGpu::Open(ShaderSet& shaders) noexcept {
    isOpen_ = false;
    pages_.Close();
    if (auto opened = textures_.Open(shaders); !opened) {
        return opened;
    }

    pages_.SetShaders(shaders);
    isOpen_ = true;
    return Result<void>::Success();
}

bool RuntimeVirtualTextureGpu::IsDeviceSupported(const graphics::Device& device) noexcept {
    const graphics::DeviceFeatures& features = device.Caps().features;
    return features.pixelStores && features.independentBlend && features.computeShaders;
}

bool RuntimeVirtualTextureGpu::IsSupported(const graphics::Device& device) const noexcept {
    return isOpen_ && IsDeviceSupported(device);
}

void RuntimeVirtualTextureGpu::BeginFrame(const SceneGpuFrame& frame) noexcept {
    if (isPending_ && frame_ == frame.number) {
        return;
    }

    // 앞 프레임의 결과를 받지 못했으면 textures_가 실패로 본다.
    frame_ = frame.number;
    isPending_ = true;
    drawn_.Clear();
    drawFailures_ = 0;
    textures_.SetSettings(settings_.textures);
    textures_.BeginFrame(frame);
}

Result<void> RuntimeVirtualTextureGpu::Update(const SceneGpuFrame& frame, RenderScene& scene,
                                              const RenderMaterialTable& materials,
                                              const RenderMeshTable& meshes,
                                              bool canDraw) noexcept {
    paints_.Clear();
    hasStatistics_ = false;
    BeginFrame(frame);
    RuntimeVirtualTextureSettings settings = settings_;
    settings.enabled = settings.enabled && IsSupported(frame.device);
    const RenderSceneId id = scene.Id();
    RenderVirtualTextureVolumeTable& volumes = scene.VirtualTextureVolumes();
    runtimeTextures_.TakePreloads(id, scene.PendingVirtualTexturePreloads());
    runtimeTextures_.Update(frame, id, volumes, settings, textures_);
    for (const VirtualTextureVolumeChoice& choice : volumes.Choices()) {
        volumes.SetUnavailable(choice.texture,
                               settings.enabled && !runtimeTextures_.Exists(id, choice.texture));
    }

    for (VirtualTextureDamage* const damage :
         {&scene.PendingVirtualTextureDamage(), &scene.TerrainVirtualTextures().Damage()}) {
        runtimeTextures_.Invalidate(id, *damage, textures_, frame.number);
        damage->Clear();
    }

    const RuntimeVirtualTextureWaitSource waited{materials, meshes, frame.handles};
    for (const VirtualTexturePageRef& page :
         waits_.Update(id, waited, textures_.System(), frame.number)) {
        textures_.InvalidatePage(page.texture, page.page, VirtualTextureDirty::Normal,
                                 frame.number);
    }

    if (!settings.enabled || !canDraw) {
        return Result<void>::Success();
    }

    if (FailingScene* const failing = FindFailing(id)) {
        failing->isRetried = true;
    }

    textures_.Update(id, frame.number);
    statisticsScene_ = id;
    hasStatistics_ = true;
    return textures_.AddPasses(frame, id);
}

Result<void>
RuntimeVirtualTextureGpu::SetMissing(const RuntimeVirtualTexturePaint& paint,
                                     const VirtualTexturePageTarget& page,
                                     Span<const RuntimeVirtualTextureWait> missing) noexcept {
    const DrawnPage drawn{paint.surface->scene, VirtualTexturePageRef{page.texture, page.page}};
    if (auto pushed = drawn_.TryPushBack(drawn); !pushed) {
        return pushed;
    }

    if (auto kept = waits_.Set(drawn.scene, drawn.page, missing, frame_); !kept) {
        return kept;
    }

    textures_.SetIncomplete(page.texture, page.page, waits_.IsIncomplete(drawn.page));
    return Result<void>::Success();
}

Result<void>
RuntimeVirtualTextureGpu::AddStorePasses(const SceneGpuFrame& frame,
                                         const RuntimeVirtualTexturePaint& paint,
                                         const RuntimeVirtualTexturePageTextures& textures,
                                         Span<const VirtualTexturePageTarget> pages) noexcept {
    const RuntimeVirtualTextureShape& shape = paint.surface->shape;
    const VirtualTextureProduceContext context{
        frame.graph,       frame.device,
        shape.layout.pool, Span<const GraphTexture>(paint.layers, shape.layout.pool.layerCount),
        paint.poolColumns, frame.number};
    if (auto stored = pages_.AddStorePasses(frame.cache, shape, context, textures, pages);
        !stored) {
        return stored;
    }

    return pages.IsEmpty() ? Result<void>::Success() : textures_.KeepLayers(frame, pages[0].pool);
}

RuntimeVirtualTextureGpu::FailingScene*
RuntimeVirtualTextureGpu::FindFailing(const RenderSceneId& scene) noexcept {
    for (FailingScene& failing : failingScenes_) {
        if (failing.scene == scene) {
            return &failing;
        }
    }

    return nullptr;
}

void RuntimeVirtualTextureGpu::FailPages(const RenderSceneId& scene, ErrorCode error) noexcept {
    Fail(scene);
    if (FailingScene* const failing = FindFailing(scene)) {
        failing->isRetried = false;
        return;
    }

    Log::Error(LogRenderer,
               "Runtime virtual texture pages of scene {Scene} could not be drawn: {Error}. Its "
               "materials read no virtual texture until a frame succeeds",
               scene.index, ErrorCodeName(error));
    // 적지 못하면 다음 실패도 알릴 뿐이다.
    (void)failingScenes_.TryPushBack(FailingScene{scene});
}

void RuntimeVirtualTextureGpu::Complete(bool executed) noexcept {
    if (!isPending_) {
        return;
    }

    isPending_ = false;
    paints_.Clear();
    if (platform::AtomicExchange(&drawFailures_, 0u) != 0) {
        // 어느 페이지의 것인지는 모른다. 기억하지 못한 장면의 것은 버린다.
        for (const DrawnPage& drawn : drawn_) {
            if (!waits_.Retry(drawn.scene, drawn.page, frame_)) {
                textures_.Fail(drawn.scene);
            }

            textures_.SetIncomplete(drawn.page.texture, drawn.page.page,
                                    waits_.IsIncomplete(drawn.page));
        }
    }

    drawn_.Clear();
    // 압축하지 못한 타일에는 옛 내용이 복사됐다. 어느 장면의 것인지 모르므로 모두 버린다.
    const bool isStored = pages_.TakeFailures() == 0;
    textures_.Complete(executed && isStored);
    for (usize index = failingScenes_.Size(); index > 0; --index) {
        FailingScene& failing = failingScenes_[index - 1];
        if (failing.isRetried && executed) {
            // 이어지던 실패가 끝났다. 다음 실패는 다시 알린다.
            (void)failingScenes_.TryRemoveAtSwap(index - 1);
        } else {
            failing.isRetried = false;
        }
    }
}

void RuntimeVirtualTextureGpu::AddStatisticsText(const graphics::Device& device,
                                                 const RenderSceneId& scene, IntVec2 size,
                                                 PostCanvasText& canvas) const noexcept {
    const VirtualTextureSystem& system = textures_.System();
    VirtualTexturePoolStatistics pools[VirtualTextureStatisticsMaxPools];
    VirtualTextureStatisticsReport report;
    report.poolCount = textures_.PoolCount();
    const usize poolCount = math::Min(report.poolCount, VirtualTextureStatisticsMaxPools);
    for (usize index = 0; index < poolCount; ++index) {
        pools[index] = textures_.PoolStatistics(index);
    }

    report.pools = Span<const VirtualTexturePoolStatistics>(pools, poolCount);
    report.isEnabled = settings_.enabled;
    report.isSupported = IsDeviceSupported(device);
    report.hasShaders = isOpen_;
    report.textures = runtimeTextures_.Count(scene);
    if (hasStatistics_ && statisticsScene_ == scene) {
        report.statistics = &system.Statistics();
    }

    report.unfinishedPages = static_cast<uint32>(waits_.Count(scene));
    report.cleanFrames = system.CleanFeedbackCount(scene);
    report.cleanFramesNeeded = textures_.FeedbackLap(scene);
    report.isSettled = IsSettled(scene, report.cleanFramesNeeded);
    (void)AddVirtualTextureStatisticsText(canvas, size, report);
}

RuntimeVirtualTextureProgress
RuntimeVirtualTextureGpu::Progress(const RenderSceneId& scene) const noexcept {
    RuntimeVirtualTextureProgress progress;
    progress.textures = runtimeTextures_.Count(scene);
    progress.drawnPages = textures_.System().DrawnPageCount(scene);
    progress.feedbackLap = textures_.FeedbackLap(scene);
    progress.isSettled = IsSettled(scene, progress.feedbackLap);
    return progress;
}

void RuntimeVirtualTextureGpu::RemoveScene(graphics::Device& device, const RenderSceneId& scene,
                                           Array<RenderHandle>& retired) noexcept {
    // 앞 프레임을 끝내지 않은 호스트에서도 없앨 수 있게 그 프레임을 실패로 닫는다.
    Complete(false);
    runtimeTextures_.RemoveScene(scene);
    waits_.RemoveScene(scene);
    if (const FailingScene* const failing = FindFailing(scene)) {
        (void)failingScenes_.TryRemoveAtSwap(static_cast<usize>(failing - failingScenes_.Data()));
    }

    textures_.RemoveScene(device, scene, retired);
}

void RuntimeVirtualTextureGpu::Release(graphics::Device& device,
                                       Array<RenderHandle>& retired) noexcept {
    Complete(false);
    runtimeTextures_.Clear();
    waits_.Clear();
    failingScenes_.Clear();
    textures_.Release(device, retired);
    pages_.Close();
    isOpen_ = false;
}

Result<void> RuntimeVirtualTextureGpu::Open(const SceneGpuFrame& frame,
                                            const RuntimeVirtualTextureShape& shape) noexcept {
    const Result<void> table = textures_.OpenPipeline(frame);
    return table ? pages_.Open(frame.cache, shape) : Result<void>::Failure(table.Error());
}

bool RuntimeVirtualTextureGpu::Prepare(const RuntimeVirtualTextureSurface& surface,
                                       const VirtualTexturePage&) noexcept {
    // 메모리가 모자라 아직 열지 못했으면 다음 프레임을 기다린다.
    return textures_.HasPipeline() && pages_.IsOpen(surface.shape);
}

Result<void> RuntimeVirtualTextureGpu::Paint(const RuntimeVirtualTextureSurface& surface,
                                             const VirtualTextureProduceContext& context,
                                             Span<const VirtualTexturePageTarget> pages) noexcept {
    auto copied = context.graph.Arena().TryNewArray<VirtualTexturePageTarget>(pages.Size());
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    for (usize index = 0; index < pages.Size(); ++index) {
        copied.Value()[index] = pages[index];
    }

    RuntimeVirtualTexturePaint paint;
    paint.surface = &surface;
    paint.pages = Span<const VirtualTexturePageTarget>(copied.Value().Data(), pages.Size());
    for (usize layer = 0; layer < context.layers.Size(); ++layer) {
        paint.layers[layer] = context.layers[layer];
    }

    paint.poolColumns = context.poolColumns;
    return paints_.TryPushBack(paint);
}

} // namespace rocks::render
