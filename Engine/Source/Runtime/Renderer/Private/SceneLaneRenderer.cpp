#include <Renderer/SceneLaneRenderer.h>

#include <Core/Diagnostics/Log.h>
#include <RenderBase/PipelineCreationFrame.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>

// 렌더 lane 장면 렌더러다(Docs/Design/Renderer 41.6c절 RS14c).
namespace rocks::render {

SceneLaneRenderer::SceneLaneRenderer(Allocator& allocator, const RendererDesc& desc,
                                     const RendererGpuDesc& gpuDesc) noexcept
    : allocator_(allocator), scenes_(allocator, desc, gpuDesc), outputs_(allocator),
      retired_(allocator), viewsToRedraw_(allocator) {
}

SceneLaneRenderer::~SceneLaneRenderer() noexcept = default;

Result<void> SceneLaneRenderer::Open(RenderLaneContext& context, ShaderSet& shaders,
                                     ShaderSet* projectShaders,
                                     const SharedConstantSlotTable& slots,
                                     const RendererGpuMaterialHooks& hooks) noexcept {
    return OpenWith(context, shaders, projectShaders, slots, hooks, nullptr);
}

Result<void> SceneLaneRenderer::OpenWith(RenderLaneContext& context, ShaderSet& shaders,
                                         ShaderSet* projectShaders,
                                         const SharedConstantSlotTable& slots,
                                         const RendererGpuMaterialHooks& hooks,
                                         PipelineCompiler* compiler) noexcept {
    if (scenes_.IsOpen() || cache_ || pool_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    graphics::Device& device = context.Device();
    auto cache = UniquePtr<PipelineCache>::TryMake(allocator_, allocator_, device, compiler);
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    cache_ = Move(cache.Value());
    auto pool = UniquePtr<GraphResourcePool>::TryMake(allocator_, allocator_, device);
    if (!pool) {
        Close(context);
        return Result<void>::Failure(pool.Error());
    }

    pool_ = Move(pool.Value());
    if (auto opened =
            scenes_.Open(device, context.Handles(), shaders, projectShaders, slots, hooks);
        !opened) {
        Close(context);
        return opened;
    }

    return Result<void>::Success();
}

Result<void> SceneLaneRenderer::Open(RenderLaneContext& context, EngineRenderResources& resources,
                                     const SharedConstantSlotTable& slots,
                                     const RendererGpuMaterialHooks& hooks) noexcept {
    if (resources.Shaders() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    RendererGpuMaterialHooks withProvider = hooks;
    if (withProvider.provider == nullptr) {
        withProvider.provider = resources.Provider();
    }

    auto compiler = resources.Compiler();
    if (!compiler) {
        return Result<void>::Failure(compiler.Error());
    }

    if (auto opened = OpenWith(context, *resources.Shaders(), resources.ProjectShaders(), slots,
                               withProvider, compiler.Value());
        !opened) {
        return opened;
    }

    resources_ = &resources;
    return Result<void>::Success();
}

void SceneLaneRenderer::Close(RenderLaneContext& context) noexcept {
    resources_ = nullptr;
    // 종료 순서는 Sandbox ScreenRenderer와 같다: 파이프라인 캐시 → 장면 → 그래프 풀.
    if (cache_) {
        cache_->Clear();
        cache_.Reset();
    }

    if (scenes_.IsOpen()) {
        scenes_.Close(context.Device(), retired_);
        RetireHandles(context);
    }

    if (pool_) {
        pool_->Clear();
        pool_.Reset();
    }
}

void SceneLaneRenderer::Render(RenderFrameContext& context,
                               const SceneFramePacket& packet) noexcept {
    PipelineCreationFrame pipelineFrame(
        resources_ != nullptr ? &resources_->PipelineLog() : nullptr, context.FrameNumber());
    if (!scenes_.IsOpen() || !cache_ || !pool_) {
        ++stats_.framesFailed;
        Log::Error(LogRenderer,
                   "A scene frame arrived before the scene lane renderer was opened; it is not "
                   "drawn");
        // 적용하지 못한 packet의 SVT 소스를 놓고 picking 요청에 거부 결과를 준다.
        scenes_.FinishFrame(context.Lane(), false, packet.scenes, retired_);
        RetireHandles(context);
        FinishViews(packet);
        return;
    }

    // 셰이더 교체를 이 프레임 경계에서도 받는다. UI 프레임만 받으면 창이 바뀌지 않는 동안(창에
    // 보이지 않는 타깃만 그리는 썸네일 등) 새 묶음을 채택할 자리가 없다. 바꾼 것이 UI 프레임이든
    // 이 프레임이든 여기서 집합을 견줘 따라간다.
    if (resources_ != nullptr) {
        resources_->PipelineLog().ApplySettings(packet.settings.system.pipelineCreation);
        (void)resources_->ApplyShaderUpdates(nullptr);
        scenes_.FollowShaders(*cache_, resources_->Shaders(), resources_->ProjectShaders());
        if (auto compiler = resources_->Compiler()) {
            compiler.Value()->ApplySettings(packet.settings.system.pipelinePrewarm);
        }

        (void)cache_->Collect();
    }

    scenes_.SetSubsurfaceSamplingChannel(packet.settings.subsurfaceSamplingChannel);
    scenes_.SetMaxAnisotropy(packet.settings.maxAnisotropy);
    scenes_.SetSparseVolumeTexturesEnabled(packet.settings.sparseVolumeTextures);
    scenes_.SetSparseVolumeTextureStreamingSettings(packet.settings.sparseVolumeTextureStreaming);
    scenes_.SetTerrainSettings(packet.settings.terrain);
    scenes_.SetPostChainSettings(packet.settings.postChain);
    scenes_.SetVolumetricCloudSettings(packet.settings.volumetricCloud);
    scenes_.SetSystemSettings(packet.settings.system);
    pool_->SetTransientAliasing(packet.settings.system.transientAliasing);
    outputs_.Clear();
    {
        RenderGraph graph(MakeRenderGraphDesc(context, *pool_));
        // 장면 하나의 실패는 RendererLaneScenes가 Error로 남기고 나머지를 그린다.
        (void)scenes_.Record(context.Device(), context.Handles(), graph, *cache_,
                             context.FrameNumber(), packet.scenes, packet.removedScenes, outputs_,
                             retired_, nullptr, &context);
        auto executed = graph.Execute();
        if (!executed) {
            ++stats_.framesFailed;
            Log::Error(LogRenderer, "The scene frame graph failed: {Error} ({Detail})",
                       ErrorCodeName(executed.Error()), graph.LastError());
            context.ReportFailure(executed.Error());
        } else {
            ++stats_.framesRendered;
            stats_.lastOutputViews = static_cast<uint32>(outputs_.Size());
        }

        // 프레임 닫기(SVT 소스·편집 picking 결과 — 49.4절 SP-RN2a)는 그래프 실행 뒤, 회수 전이다.
        scenes_.FinishFrame(context.Lane(), executed.IsOk(), packet.scenes, retired_);
    }

    // 장면 도우미의 handle(직전 HZB 등)은 그래프가 실행된 뒤 회수한다.
    RetireHandles(context);
    FinishViews(packet);
}

void SceneLaneRenderer::FinishViews(const SceneFramePacket& packet) noexcept {
    if (const Span<const ViewId> views = scenes_.ViewsToRedraw(); !views.IsEmpty()) {
        platform::LockGuard lock(redrawGate_);
        // 알리지 못한 view는 다음에 다시 그릴 때까지 흐린 채로 남을 뿐이다.
        (void)viewsToRedraw_.TryAppend(views);
    }

    if (packet.hasPausedViews) {
        (void)pausedFramesFinished_.FetchAdd<platform::MemoryOrder::Release>(1);
    }
}

Result<void> SceneLaneRenderer::TakeViewsToRedraw(Array<ViewId>& out) noexcept {
    platform::LockGuard lock(redrawGate_);
    auto taken = out.TryAppend(viewsToRedraw_.View());
    if (taken) {
        viewsToRedraw_.Clear();
    }

    return taken;
}

void SceneLaneRenderer::RetireHandles(RenderLaneContext& context) noexcept {
    for (const RenderHandle handle : retired_) {
        (void)context.Lane().Retire(handle);
    }

    retired_.Clear();
}

} // namespace rocks::render
