#include <Renderer/RendererLaneScenes.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/PipelineCompiler.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <RenderData/SceneBufferLimits.h>
#include <Renderer/FsrUpscaler.h>
#include <Renderer/PathTracingDenoiserRegistry.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SuperResolutionUpscaler.h>
#include <Renderer/TemporalUpscalerRegistry.h>

namespace rocks::render {

RendererLaneScenes::RendererLaneScenes(Allocator& allocator, const RendererDesc& desc,
                                       const RendererGpuDesc& gpuDesc) noexcept
    : allocator_(allocator), temporalUpscalers_(gpuDesc.temporalUpscalers),
      pathTracingDenoisers_(gpuDesc.pathTracingDenoisers), renderer_(allocator, desc),
      gpu_(allocator, renderer_, gpuDesc), utilityPrewarm_(GenerateMipsComputeType.hash),
      unsettledViews_(allocator), viewsToRedraw_(allocator) {
}

Result<void> RendererLaneScenes::Open(graphics::Device& device, RenderHandleTable& handles,
                                      ShaderSet& shaders, ShaderSet* projectShaders,
                                      const SharedConstantSlotTable& slots,
                                      const RendererGpuMaterialHooks& hooks) noexcept {
    if (auto opened = gpu_.Open(shaders, projectShaders, slots); !opened) {
        return opened;
    }

    // 엔진이 싣는 외부 업스케일러다(Docs/Design/Renderer 50.6절 5 등록). 지원 안 함도 등록되고
    // 고르기가 Unsupported로 알린다. Close가 놓으므로 다시 열면 다시 등록된다.
    auto fsr = UniquePtr<FsrUpscaler>::TryMake(allocator_, allocator_, &shaders);
    if (!fsr) {
        Log::Error(LogRenderer, "The FSR upscaler could not be created: {Error}",
                   ErrorCodeName(fsr.Error()));
        return Result<void>::Failure(fsr.Error());
    }

    if (auto registered = gpu_.SetTemporalUpscalerAdapter(
            device.Caps(), UniquePtr<TemporalUpscalerAdapter>(Move(fsr.Value())));
        !registered) {
        Log::Error(LogRenderer, "The FSR upscaler could not be registered: {Error}",
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    // 엔진의 temporal super resolution(54.2절 TS2)이다. 장치가 받지 못하면 지원 안 함으로 등록되고
    // 내장 TAA가 대신한다.
    auto superResolution = UniquePtr<SuperResolutionUpscaler>::TryMake(
        allocator_, allocator_, device.Caps().limits.textureSize2D, &shaders);
    if (!superResolution) {
        Log::Error(LogRenderer, "The super resolution upscaler could not be created: {Error}",
                   ErrorCodeName(superResolution.Error()));
        return Result<void>::Failure(superResolution.Error());
    }

    if (auto registered = gpu_.SetTemporalUpscalerAdapter(
            device.Caps(), UniquePtr<TemporalUpscalerAdapter>(Move(superResolution.Value())));
        !registered) {
        Log::Error(LogRenderer, "The super resolution upscaler could not be registered: {Error}",
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    RegisterPluginUpscalers(device);
    RegisterPathTracingDenoiser(device);

    if (projectShaders != nullptr) {
        if (auto installed = gpu_.InstallMaterialContext(handles, hooks); !installed) {
            return installed;
        }
    }

    handles_ = &handles;
    hooks_ = hooks;
    open_ = true;
    return Result<void>::Success();
}

void RendererLaneScenes::FollowShaders(PipelineCache& cache, ShaderSet* engineShaders,
                                       ShaderSet* projectShaders) noexcept {
    if (!open_) {
        return;
    }

    // 엔진 집합이 먼저다. 머티리얼 판정이 엔진 집합의 셰이더를 함께 쓴다.
    if (engineShaders != nullptr && engineShaders->Epoch() != failedEngineEpoch_ &&
        !gpu_.ReplaceEngineShaders(cache, *engineShaders)) {
        failedEngineEpoch_ = engineShaders->Epoch();
    }

    if (auto replaced = gpu_.ReplaceProjectShaders(cache, projectShaders); !replaced) {
        Log::Error(LogRenderer,
                   "Renderer could not take the new project shader set: {Error}; the current "
                   "one stays",
                   ErrorCodeName(replaced.Error()));
        return;
    }

    if (projectShaders != nullptr && !gpu_.MaterialContextInstalled()) {
        // 실패한 까닭은 InstallMaterialContext가 적는다. 다음 프레임에 다시 시도한다.
        (void)gpu_.InstallMaterialContext(*handles_, hooks_);
    }
}

void RendererLaneScenes::PrewarmEngineCompute(PipelineCache& cache) noexcept {
    if (open_) {
        enginePrewarm_.Follow(cache, gpu_.EngineShaders());
        projectPrewarm_.Follow(cache, gpu_.ProjectShaders());
    }
}

void RendererLaneScenes::FollowResources(PipelineCache& cache, EngineRenderResources& resources,
                                         const PipelinePrewarmSettings& settings) noexcept {
    // 스레드의 수는 첫 요청에서 굳는다. 그래서 설정이 먼저다.
    if (auto compiler = resources.Compiler()) {
        compiler.Value()->ApplySettings(settings);
    }

    FollowShaders(cache, resources.Shaders(), resources.ProjectShaders());
    if (open_ && settings.enabled && settings.engineCompute) {
        PrewarmEngineCompute(cache);
        if (auto utilities = resources.UtilityPipelines()) {
            utilityPrewarm_.Follow(*utilities.Value(), resources.Shaders());
        }
    }

    (void)cache.Collect();
}

Result<void> RendererLaneScenes::Record(graphics::Device& device, RenderHandleTable& handles,
                                        RenderGraph& graph, PipelineCache& cache,
                                        uint64 frameNumber, Span<const RendererFramePacket> packets,
                                        Span<const RenderSceneId> removedScenes,
                                        Array<RendererSceneOutput>& outputs,
                                        Array<RenderHandle>& retired,
                                        RendererDisplayTarget* display,
                                        RenderLaneContext* lane) noexcept {
    if (!open_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 아래 루프는 packet마다 ApplyFrame을 부른다(소스 수명은 ApplyFrame이 맡는다 — 48.9절 1).
    packetsApplied_ = true;
    frameNumber_ = frameNumber;
    // 공급자 묶음 상태가 바뀌었으면 다시 판정한다(MaterialSystem 11.6절 MDS-3 세부).
    gpu_.RefreshBundleProvision();
    for (const RenderSceneId scene : removedScenes) {
        gpu_.RemoveScene(device, scene, retired);
        (void)renderer_.RemoveScene(scene);
    }

    Result<void> first = Result<void>::Success();
    for (const RendererFramePacket& packet : packets) {
        const char* stage = "apply";
        ErrorCode error = ErrorCode::None;
        // 인스턴스 목록과 light grid 버퍼의 상한은 장치 값이다(24.4절 RS1c2).
        renderer_.SetMaxInstanceIndices(device.Caps().limits.texelBufferElements);
        renderer_.SetMaxLightGridEntries(device.Caps().limits.texelBufferElements);
        // GPU Scene과 묶음 테이블 버퍼의 상한도 장치 값이다(55.4절).
        renderer_.SetMaxSceneBufferElements(SceneBufferElementLimit(
            device.Caps().limits.texelBufferElements, device.Caps().limits.bufferBytes));
        // 그림자 atlas 상한도 장치 값이다(26.4절 — 넘으면 낮은 우선부터 강등).
        renderer_.SetShadowAtlasDeviceLimit(device.Caps().limits.textureSize2D);
        // 지형 자료 버퍼 원소 상한도 장치 값이다(45.2.9절 TNR1b3 — typed buffer).
        renderer_.SetMaxTerrainDataElements(device.Caps().limits.texelBufferElements);
        // 입자 자료 버퍼도 같다(53.13절).
        renderer_.SetMaxParticleDataElements(device.Caps().limits.texelBufferElements);
        // 라이트맵 texel 상태 버퍼도 같다(42.5g절).
        renderer_.SetMaxLightmapTexelElements(device.Caps().limits.texelBufferElements);
        // 방식 능력은 이 장치의 것이다(36.4a절 — 낮춤 판단이 적용 안에서 쓴다).
        renderer_.SetIndirectLightingCaps(gpu_.IndirectLightingCapsFor(device));
        renderer_.SetStaticShadowCaps(gpu_.StaticShadowCapsFor(device));
        // 거리장 능력과 atlas 크기 상한도 이 장치의 것이다(37.5b절 RDD16).
        renderer_.SetDistanceFieldCaps(gpu_.DistanceFieldCapsFor(device));
        // Polyte 능력과 page 버퍼 상한도 이 장치의 것이다(Docs/Design/Polyte 1.3절).
        PolyteCaps polyteCaps = PolyteCapsOf(device);
        polyteCaps.deferredShaders = gpu_.HasDeferredShaders();
        renderer_.SetPolyteCaps(polyteCaps);
        VirtualShadowCaps virtualShadowCaps = VirtualShadowCapsOf(device);
        virtualShadowCaps.supported = virtualShadowCaps.supported && gpu_.HasVirtualShadowShaders();
        renderer_.SetVirtualShadowCaps(virtualShadowCaps);
        renderer_.SetRaySceneCaps(gpu_.RaySceneCapsFor(device));
        renderer_.SetVirtualTextureSupport(gpu_.SupportsVirtualTextures(device));
        // Wireframe 보기 모드 능력도 이 장치의 것이다(42.5c절 RN6c).
        renderer_.SetWireframeFill(device.Caps().features.wireframeFill);
        renderer_.SetLightmapDensityShaders(gpu_.HasLightmapDensityShaders());
        renderer_.SetStationaryLightOverlapShaders(gpu_.HasStationaryLightOverlapShaders());
        // 노출 readback 회수는 BuildViews(ApplyFrame) 앞이다(51.4.1절 — UE 지연 2프레임).
        gpu_.CollectSceneReadbacks(device, packet.scene);
        if (auto applied = renderer_.ApplyFrame(packet, frameNumber); !applied) {
            error = applied.Error();
        } else if (auto uploaded = gpu_.UploadScene(device, handles, packet.scene); !uploaded) {
            stage = "upload";
            error = uploaded.Error();
        } else if (auto added = gpu_.AddScenePasses(device, handles, graph, cache, packet.scene,
                                                    outputs, retired, display, lane);
                   !added) {
            stage = "scene passes";
            error = added.Error();
        }

        if (error != ErrorCode::None) {
            gpu_.FailVirtualTextures(packet.scene);
            Log::Error(LogRenderer, "Render scene {Scene} frame {Frame} failed at {Stage}: {Error}",
                       static_cast<uint64>(packet.scene.index), frameNumber, stage,
                       ErrorCodeName(error));
            if (first) {
                first = Result<void>::Failure(error);
            }
        }
    }

    return first;
}

void RendererLaneScenes::FinishFrame(RenderLane& lane, bool executed,
                                     Span<const RendererFramePacket> packets,
                                     Array<RenderHandle>& retired) noexcept {
    if (!packetsApplied_) {
        for (const RendererFramePacket& packet : packets) {
            ReleaseUnappliedStreamSources(packet);
            RejectUnappliedVolumeLightmaps(packet);
        }
    }

    const bool isDrawn = packetsApplied_ && executed;
    packetsApplied_ = false;
    gpu_.FinishVolumeLightmaps(executed, retired);
    gpu_.CompleteVirtualTextures(executed);
    viewsToRedraw_.Clear();
    if (isDrawn) {
        CollectViewsToRedraw(packets);
    }

    gpu_.PostEditorPickReadbacks(lane, executed, packets, retired);
    gpu_.PostTerrainGrassReadbacks(lane, executed, packets, retired);
    gpu_.PostSurfaceTraceReadbacks(lane, executed, packets, retired);
    gpu_.PostTargetDrawResults(lane, executed, packets);
}

void RendererLaneScenes::CollectViewsToRedraw(Span<const RendererFramePacket> packets) noexcept {
    for (const RendererFramePacket& packet : packets) {
        const RuntimeVirtualTextureProgress progress =
            gpu_.VirtualTextures().Progress(packet.scene);
        const bool hasChanges = HasSceneChanges(packet.changes);
        // 반사 capture는 프레임마다 몇 개만 찍는다. 이어서 그리지 않는 화면은 남은 것을 찍을
        // 프레임이 오지 않는다(Docs/Design/Renderer 53.9절).
        const RenderScene* scene = renderer_.FindScene(packet.scene);
        const bool hasCapturesLeft =
            scene != nullptr && scene->ReflectionCaptures().CapturesLeft() != 0;
        // 메시를 바꾸기 전의 준비와, 상한 때문에 다음 프레임으로 밀린 BLAS와 불투명도 테이블도
        // 그리는 프레임이 있어야 나아간다(53.14.8절).
        const RaySceneInstances* rayScene = renderer_.RayScenes().FindScene(packet.scene);
        const bool hasRaysLeft = (scene != nullptr && scene->HasWaitingMeshPrepares()) ||
                                 (rayScene != nullptr && rayScene->IsUnfinished());
        for (const ViewDesc& view : packet.views) {
            // 적지 못한 view는 흐린 채로 남을 뿐이다.
            const bool isUnsettled = unsettledViews_.Note(view, hasChanges, progress, frameNumber_);
            const bool waitsForWork =
                (hasCapturesLeft || hasRaysLeft) && !view.realtimeUpdate && !view.id.IsNull();
            if (isUnsettled || waitsForWork) {
                (void)viewsToRedraw_.TryPushBack(view.id);
            }
        }
    }
}

void RendererLaneScenes::RegisterPluginUpscalers(graphics::Device& device) noexcept {
    if (temporalUpscalers_ == nullptr) {
        return;
    }

    for (uint32 index = 0; index < TemporalUpscalerMethodCount; ++index) {
        const auto method = static_cast<TemporalUpscalerMethod>(index);
        const TemporalUpscalerFactory factory = temporalUpscalers_->Factory(method);
        if (factory == nullptr) {
            continue;
        }

        auto made = factory(allocator_, device);
        if (!made) {
            Log::Error(LogRenderer,
                       "The temporal upscaler plugin for method {Method} could not be created: "
                       "{Error}; the method stays unregistered",
                       index, ErrorCodeName(made.Error()));
            continue;
        }

        if (made.Value()->Method() != method) {
            Log::Error(LogRenderer,
                       "The temporal upscaler plugin for method {Method} made an adapter for "
                       "method {Adapter}; the method stays unregistered",
                       index, static_cast<uint32>(made.Value()->Method()));
            continue;
        }

        if (auto registered = gpu_.SetTemporalUpscalerAdapter(device.Caps(), Move(made.Value()));
            !registered) {
            Log::Error(LogRenderer,
                       "The temporal upscaler plugin for method {Method} could not be registered: "
                       "{Error}; the method stays unregistered",
                       index, ErrorCodeName(registered.Error()));
        }
    }
}

void RendererLaneScenes::RegisterPathTracingDenoiser(graphics::Device& device) noexcept {
    const PathTracingDenoiserFactory factory =
        pathTracingDenoisers_ != nullptr ? pathTracingDenoisers_->Factory() : nullptr;
    if (factory == nullptr || !gpu_.RaySceneCapsFor(device).pathTracing) {
        return;
    }

    auto made = factory(allocator_, device);
    auto registered = made ? gpu_.SetPathTracingDenoiser(Move(made.Value()))
                           : Result<void>::Failure(made.Error());
    if (!registered) {
        Log::Error(LogRenderer,
                   "The path tracing denoiser plugin could not be used: {Error}; path traced "
                   "images keep their noise",
                   ErrorCodeName(registered.Error()));
    }
}

void RendererLaneScenes::Close(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    gpu_.Close(device, retired);
    // 다시 열면 가상 텍스처도 처음부터 채운다. 닫기 전에 센 바퀴를 잇지 않는다.
    unsettledViews_.Clear();
    viewsToRedraw_.Clear();
    // 다시 열면 캐시도 새것이라 같은 집합이어도 다시 청해야 한다.
    enginePrewarm_.Reset();
    projectPrewarm_.Reset();
    utilityPrewarm_.Reset();
    open_ = false;
}

} // namespace rocks::render
