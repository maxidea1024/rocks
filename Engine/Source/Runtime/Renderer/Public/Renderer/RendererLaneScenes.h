#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/EngineComputePrewarm.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/RuntimeVirtualTextureUnsettledViews.h>

namespace rocks::render {

class EngineRenderResources;
class ShaderSet;
class SharedConstantSlotTable;

// 렌더 lane 처리기가 장면 packet을 그리는 도우미다(Docs/Design/Renderer 23.7절 RS0b4c). Renderer와
// RendererGpu를 갖고, 한 lane 프레임의 장면 packet들(게임 lane RenderSceneConnection이 만든 월드
// 순 packet)을 적용·업로드한 뒤 처리기의 그래프에 장면 pass와 후처리 사슬을 더한다. 처리기가
// 표시 대상(스왑체인)을 주면 사슬이 거기에 쓰고(29.2절 RS6a), UI·present는 처리기 몫이다.
//
// 사용 예(처리기 — 렌더 lane):
//   OnLaneStart: scenes.Open(device, handles, *resources.Shaders(), resources.ProjectShaders(),
//                            slots);
//   프레임 함수:
//     render::RendererDisplayTarget display{swapChain};
//     scenes.Record(device, handles, graph, cache, context.FrameNumber(), packet.scenes,
//                   packet.removedScenes, outputs, retired, &display, &context);
//     // display.written이면 UI(Load) → 그래프 실행 → FinishFrame → retired를 lane Retire
//     scenes.FinishFrame(context.Lane(), executed.IsOk(), packet.scenes, retired);
//   OnLaneStop: scenes.Close(device, retired);
//
// 스레드: 렌더 lane(장치 소유 스레드) 전용이다.
class ROCKS_RENDERER_API RendererLaneScenes {
public:
    RendererLaneScenes(Allocator& allocator, const RendererDesc& desc,
                       const RendererGpuDesc& gpuDesc) noexcept;

    RendererLaneScenes(const RendererLaneScenes&) = delete;
    RendererLaneScenes& operator=(const RendererLaneScenes&) = delete;

    // RendererGpu를 열고 엔진이 싣는 외부 업스케일러(FSR — 50.6절 5 등록)와 플러그인 공장
    // (RendererGpuDesc::temporalUpscalers — 50.7절 UP3c)이 만든 어댑터를 device의 능력으로 등록한
    // 뒤 머티리얼 판정 문맥을 건다(Project 집합이 있을 때). 플러그인 공장·등록 실패는 Error 로그와
    // 그 방식 미등록이고 계속한다(외부 SDK가 렌더러를 막지 않는다 — 고르기가 NotRegistered를
    // 알린다). hooks는 머티리얼 묶음 공급자다.
    // 오류: RendererGpu::Open·FSR 할당·등록·InstallMaterialContext의 오류.
    Result<void> Open(graphics::Device& device, RenderHandleTable& handles, ShaderSet& shaders,
                      ShaderSet* projectShaders, const SharedConstantSlotTable& slots,
                      const RendererGpuMaterialHooks& hooks = {}) noexcept;

    // 사라진 장면을 놓고(Renderer·RendererGpu RemoveScene), packets를 순서대로 적용
    // (Renderer::ApplyFrame — frameNumber는 lane 프레임 번호) → 업로드 → 장면 pass(graph)한다.
    // outputs에 packet 순·view 순 결과를 붙이고, 그래프 실행 뒤 회수할 handle을 retired에 붙인다.
    // display가 있으면 장면 색 view마다 후처리 사슬이 그 스왑체인에
    // 쓴다(RendererGpu::AddScenePasses). 한 packet이 실패해도 나머지는 계속하고 첫 오류를
    // 돌려준다(그 장면은 Log Error). lane은 이 프레임의 문맥이다. 다른 모듈이 render target에
    // 그리는 요청(RenderTargetPasses)이 쓰고, null이면 그 요청만 실패한다. 오류: Open 전 NotReady,
    // 적용·업로드·pass 오류.
    Result<void> Record(graphics::Device& device, RenderHandleTable& handles, RenderGraph& graph,
                        PipelineCache& cache, uint64 frameNumber,
                        Span<const RendererFramePacket> packets,
                        Span<const RenderSceneId> removedScenes,
                        Array<RendererSceneOutput>& outputs, Array<RenderHandle>& retired,
                        RendererDisplayTarget* display = nullptr,
                        RenderLaneContext* lane = nullptr) noexcept;

    // 자원 주인이 지금 쓰는 셰이더 집합을 따라간다(Docs/Design/Renderer 23.10절 RS0b6,
    // MaterialSystem 11.6절 MDS-3 세부). 프레임 첫머리, EngineRenderResources::ApplyShaderUpdates
    // 뒤에 프레임마다 부른다. 같은 집합이면 아무 일도 하지 않는다. cache는 Record에 넘기는 것이고,
    // 옛 집합의 파이프라인은 새 집합을 연 뒤에 여기서 회수한다. 그래서 ApplyShaderUpdates에는 이
    // cache를 넘기지 않는다(넘기면 새 집합을 열지 못했을 때 지금 쓰는 파이프라인이 사라진다).
    //
    // 실패하면 Error를 남기고 지금 집합으로 계속 그린다. 열지 못한 엔진 집합은 다시 시도하지 않고
    // 다음 집합을 기다린다. Open 전에는 아무 일도 하지 않는다.
    //
    // 사용 예:
    //   (void)resources.ApplyShaderUpdates(nullptr);
    //   scenes.FollowShaders(cache, resources.Shaders(), resources.ProjectShaders());
    void FollowShaders(PipelineCache& cache, ShaderSet* engineShaders,
                       ShaderSet* projectShaders) noexcept;

    // 지금 쓰는 두 집합의 엔진 compute 파이프라인을 cache에 미리 청한다(EngineComputePrewarm,
    // Docs/Design/PipelinePrewarm 5b장). 집합마다 한 번이므로 프레임마다 불러도 된다. 처음 쓰는
    // 기능이 드라이버의 컴파일을 기다리느라 프레임이 끊기는 것을 막는다. cache는 Record에 넘기는
    // 것이다. FollowShaders와 PipelineCompiler::ApplySettings 뒤에 부른다.
    void PrewarmEngineCompute(PipelineCache& cache) noexcept;

    // 프레임 첫머리에 셰이더와 파이프라인에 관한 일을 차례대로 한다: settings를 컴파일러에
    // 적용하고, FollowShaders로 집합을 따라가고, 설정이 켜졌으면 엔진 compute를 미리 청하고
    // (PrewarmEngineCompute와 밉 만들기), cache가 버린 항목을 거둔다. ApplyShaderUpdates 뒤에
    // 프레임마다 부른다. Open 전에는 설정을 적용하고 cache를 거두기만 한다.
    //
    // cache는 Record에 넘기는 것이고, resources.Compiler()를 주고 만든 것이어야 한다. 컴파일러 없이
    // 만들면 그리기는 되지만 아무것도 미리 만들지 않는다.
    //
    // 사용 예:
    //   (void)resources.ApplyShaderUpdates(nullptr);
    //   scenes.FollowResources(cache, resources, settings.system.pipelinePrewarm);
    void FollowResources(PipelineCache& cache, EngineRenderResources& resources,
                         const PipelinePrewarmSettings& settings) noexcept;

    // 프레임을 닫는다 — 그래프 실행 뒤(실행하지 않은 프레임이면 executed 거짓), retired 회수 전에
    // 프레임마다 한 번 부른다(Record를 부르지 않았거나 실패한 프레임도). (1) 이번 프레임 Record가
    // 렌더러에 넘기지 못한 packet의 SVT 스트리밍 소스를 놓는다(48.9절 1 —
    // ReleaseUnappliedStreamSources), 볼륨 라이트맵 추가를 거부로 알린다(30.6.10절 —
    // RejectUnappliedVolumeLightmaps), (2) 편집 picking 결과의 readback을 게시하고
    // 결과가 없는 요청은 거부 결과를 받는다(49.4절 SP-RN2a — RendererGpu::PostEditorPickReadbacks).
    //
    // 사용 예(렌더 lane 처리기):
    //   (void)scenes.Record(..., packet.scenes, ...);
    //   auto executed = graph.Execute();
    //   scenes.FinishFrame(context.Lane(), executed.IsOk(), packet.scenes, retired);
    void FinishFrame(RenderLane& lane, bool executed, Span<const RendererFramePacket> packets,
                     Array<RenderHandle>& retired) noexcept;

    // 마지막으로 닫은 프레임에 그린 view 가운데 다음 프레임에 다시 그려야 하는 것이다. 바뀔 때만
    // 그리는 view만 든다. 까닭은 가상 텍스처(RuntimeVirtualTextureUnsettledViews), 아직 찍지 못한
    // 반사 capture(ReflectionCaptureTable::CapturesLeft), 덜 만든 광선 추적 장면
    // (RaySceneInstances::IsUnfinished)과 기다리는 준비 요청이다. 다음 FinishFrame까지 유효하다.
    Span<const ViewId> ViewsToRedraw() const noexcept {
        return viewsToRedraw_.View();
    }

    // 모든 장면 GPU 자원을 놓는다(handle은 retired). 그 뒤 Open 전 상태다.
    void Close(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    // subsurface profile atlas 표본 채널을 준다(32.6.10절 RS9b1b2b — 렌더 lane은 설정을 읽지
    // 않는다: 호스트가 게임 lane에서 render.subsurface.profile.sampling_channel을 읽어 lane
    // packet에 싣고 Record 전에 이것을 부른다). 바뀌면 다음 Record가 atlas 전체를 다시 만든다.
    void SetSubsurfaceSamplingChannel(SubsurfaceSamplingChannel channel) noexcept {
        renderer_.SetSubsurfaceSamplingChannel(channel);
    }

    // 장치 기본 이방성으로 줄 값을 준다(33.2절 — 렌더 lane은 설정을 읽지 않는다: 호스트가 게임
    // lane에서 render.max_anisotropy(MaxAnisotropySetting)를 읽어 lane packet에 싣고 Record 전에
    // 이것을 부른다). 다음 Record의 장면 pass가 장치에 준다.
    void SetMaxAnisotropy(uint32 maxAnisotropy) noexcept {
        renderer_.SetMaxAnisotropy(maxAnisotropy);
    }

    // sparse volume texture GPU 자원을 만드는가를 준다(48.8절 4 — 호스트가 게임 lane에서
    // render.sparse_volume_texture(SparseVolumeTextureSetting)를 읽어 lane packet에 싣고 Record
    // 전에 이것을 부른다).
    void SetSparseVolumeTexturesEnabled(bool enabled) noexcept {
        renderer_.SetSparseVolumeTexturesEnabled(enabled);
    }

    // sparse volume texture 스트리밍 설정을 준다(48.9절 9 — 호스트가 게임 lane에서
    // SparseVolumeTextureStreamingSetting을 읽어 lane packet에 싣고 Record 전에 이것을 부른다).
    void SetSparseVolumeTextureStreamingSettings(
        const SparseVolumeTextureStreamingSettings& settings) noexcept {
        renderer_.SetSparseVolumeTextureStreamingSettings(settings);
    }

    // 지형 렌더 설정을 준다(45.2.9절 TNR1b3 — 렌더 lane은 설정을 읽지 않는다: 호스트가 게임
    // lane에서 TerrainRenderSettingsFromCVars()로 만들어 lane packet에 싣고 Record 전에 이것을
    // 부른다). 다음 Record의 장면 적용이 쓴다.
    void SetTerrainSettings(const TerrainRenderSettings& settings) noexcept {
        renderer_.SetTerrainSettings(settings);
    }

    // 실행 중에 바뀌는 렌더러 설정을 준다(53.1절 FU1 — 렌더 lane은 설정을 읽지 않는다: 호스트가
    // 게임 lane에서 RendererSystemSettingsFromCVars()로 만들어 lane packet에 싣고 Record 전에
    // 이것을 부른다).
    void SetSystemSettings(const RendererSystemSettings& settings) noexcept {
        renderer_.SetSystemSettings(settings);
        gpu_.SetSystemSettings(settings);
    }

    // 후처리 사슬 설정을 준다(41.6c절 개정 606 — 렌더 lane은 설정을 읽지 않는다: 호스트가 게임
    // lane에서 PostChainSettingsFromCVars()로 만들어 lane packet에 싣고 Record 전에 이것을 부른다).
    void SetPostChainSettings(const PostChainSettings& settings) noexcept {
        renderer_.SetPostChainSettings(settings);
    }

    // 볼륨 구름 설정을 준다(44.5f절 VC6h2 — 호스트가 게임 lane에서
    // VolumetricCloudSettingsFromCVars()로 만들어 lane packet에 싣고 Record 전에 이것을 부른다).
    void SetVolumetricCloudSettings(const VolumetricCloudSettings& settings) noexcept {
        renderer_.SetVolumetricCloudSettings(settings);
    }

    const Renderer& GetRenderer() const noexcept {
        return renderer_;
    }

    // scene의 볼륨 라이트맵이 지금 쓰는 벽돌과 조각의 수다(진단 —
    // RendererGpu::VolumeLightmapStatsOf). 없는 장면이면 모두 0이다.
    VolumeLightmapStats VolumeLightmapStatsOf(RenderSceneId scene) const noexcept {
        return gpu_.VolumeLightmapStatsOf(scene);
    }

    // 외부 업스케일러마다 이 장치에서 쓸 수 있는가다(Renderer 50.5절). Open이 채운다. 렌더 lane
    // 전용이다: 게임 lane에 보일 호스트는 Open 뒤에 값을 옮겨 둔다.
    //
    // 사용 예:
    //   const bool dlss = scenes.UpscalerAvailability()
    //                         .methods[static_cast<usize>(TemporalUpscalerMethod::Dlss)].supported;
    const TemporalUpscalerAvailability& UpscalerAvailability() const noexcept {
        return gpu_.TemporalUpscalerAvailabilityInfo();
    }

    // device에서 쓸 수 있는 간접광 방식이다(Open 뒤, 렌더 lane 전용).
    //
    // 사용 예:
    //   const IndirectLightingCaps caps = scenes.IndirectLightingSupport(device);
    //   const bool radia = caps.radiaDevice && caps.meshDistanceFields;
    IndirectLightingCaps IndirectLightingSupport(const graphics::Device& device) const noexcept {
        return gpu_.IndirectLightingCapsFor(device);
    }

    // device에서 쓸 수 있는 광선 추적과 경로 추적이다(Open 뒤, 렌더 lane 전용).
    //
    // 사용 예:
    //   const RaySceneCaps rays = scenes.RayTracingSupport(device);
    //   const bool pathTracing = rays.pathTracing && rays.hitMaterials;
    RaySceneCaps RayTracingSupport(const graphics::Device& device) const noexcept {
        return gpu_.RaySceneCapsFor(device);
    }

    // 마지막으로 그린 장면의 지형 그리기 기록이다(시험·진단 —
    // RendererGpu::LastFrameTerrainDraws). 다음 Record 전까지만 쓴다.
    Span<const TerrainDrawRecord> LastFrameTerrainDraws() const noexcept {
        return gpu_.LastFrameTerrainDraws();
    }

private:
    void CollectViewsToRedraw(Span<const RendererFramePacket> packets) noexcept;
    // 플러그인 업스케일러 공장을 칸마다 불러 등록한다(Open — 실패는 로그만).
    void RegisterPluginUpscalers(graphics::Device& device) noexcept;
    // 플러그인의 잡음 제거기를 만들어 넣는다. 경로를 추적하지 못하는 장치면 만들지 않는다(Open —
    // 실패는 로그만).
    void RegisterPathTracingDenoiser(graphics::Device& device) noexcept;

    Allocator& allocator_;
    const TemporalUpscalerRegistry* temporalUpscalers_ = nullptr;
    const PathTracingDenoiserRegistry* pathTracingDenoisers_ = nullptr;
    Renderer renderer_;
    RendererGpu gpu_;
    EngineComputePrewarm enginePrewarm_;
    EngineComputePrewarm projectPrewarm_;
    // 밉을 만드는 캐시(EngineRenderResources::UtilityPipelines)에 청한다.
    EngineComputePrewarm utilityPrewarm_;
    // Open의 handle 테이블과 hook이다(나중에 생긴 Project 집합의 판정 문맥 설치 — MDS-3 세부).
    RenderHandleTable* handles_ = nullptr;
    RendererGpuMaterialHooks hooks_;
    bool open_ = false;
    // 열지 못한 엔진 집합의 epoch다(epoch는 집합마다 다르다).
    uint64 failedEngineEpoch_ = 0;
    // 이번 프레임 Record가 packet마다 ApplyFrame을 불렀다(FinishFrame이 지운다).
    bool packetsApplied_ = false;
    // 마지막 Record의 프레임이다.
    uint64 frameNumber_ = 0;
    RuntimeVirtualTextureUnsettledViews unsettledViews_;
    Array<ViewId> viewsToRedraw_;
};

} // namespace rocks::render
