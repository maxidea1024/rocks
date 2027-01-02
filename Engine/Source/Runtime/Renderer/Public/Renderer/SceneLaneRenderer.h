#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphResourcePool.h>
#include <Renderer/RendererLaneScenes.h>
#include <Renderer/SceneFramePacket.h>

namespace rocks::render {

class ShaderSet;
class SharedConstantSlotTable;

// 렌더 lane 장면 렌더러 통계다(렌더 lane 값 — Inline 모드이거나 lane이 멈춘 뒤 읽는다).
struct SceneLaneRendererStats {
    // 그래프를 실행한 장면 프레임 수와 실패(열리지 않음·그래프 실패) 수다.
    uint64 framesRendered = 0;
    uint64 framesFailed = 0;
    // 마지막으로 그린 프레임의 view 결과 수다.
    uint32 lastOutputViews = 0;
};

// 렌더 lane에서 장면 프레임을 그리는 객체다(Docs/Design/Renderer 41.6c절 RS14c — UI의
// UiLaneRenderer 짝). Renderer·RendererGpu(RendererLaneScenes)와 파이프라인 캐시·그래프 자원 풀을
// 갖고, 장면 프레임마다 자기 그래프에 장면 pass를 기록·실행한다. 표시 대상은 view 출력
// 대상(ViewDesc::outputTarget — UI 렌더 타깃)이다. 스왑체인에는 쓰지 않는다. 게임 lane 짝은
// LaneSceneRenderer다.
//
// 사용 예(처리기 — 렌더 lane):
//   OnLaneStart: scenes.Open(context, shaders, projectShaders, slots, hooks);
//   OnLaneStop:  scenes.Close(context);
//   (프레임은 LaneSceneRenderer::Submit이 보낸 함수가 Render를 부른다.)
//
// 스레드: 렌더 lane 전용이다(생성·소멸은 lane 밖이어도 되지만 Open·Close·Render는 lane 작업 안).
class ROCKS_RENDERER_API SceneLaneRenderer {
public:
    SceneLaneRenderer(Allocator& allocator, const RendererDesc& desc,
                      const RendererGpuDesc& gpuDesc) noexcept;
    ~SceneLaneRenderer() noexcept;

    SceneLaneRenderer(const SceneLaneRenderer&) = delete;
    SceneLaneRenderer& operator=(const SceneLaneRenderer&) = delete;

    // 파이프라인 캐시·그래프 풀을 만들고 RendererLaneScenes를 연다. 실패하면 연 것을 되돌린다.
    // 오류: 할당 실패, RendererLaneScenes::Open의 오류. 이미 열렸으면 Busy.
    Result<void> Open(RenderLaneContext& context, ShaderSet& shaders, ShaderSet* projectShaders,
                      const SharedConstantSlotTable& slots,
                      const RendererGpuMaterialHooks& hooks = {}) noexcept;

    // 엔진 렌더 자원을 따라가는 판이다(MaterialSystem 11.6절 MDS-3 세부): 집합 둘과 공급자(hooks의
    // provider가 null이면 resources.Provider())를 resources에서 읽고, Render마다 맨 앞에서 교체를
    // 적용(ApplyShaderUpdates)하고 Project 집합 교체(epoch)를 따른다. 같은 lane의 다른 렌더러(UI)도
    // 자기 프레임 맨 앞에서 적용해도 된다 — 먼저 온 프레임이 받고 나머지는 집합 비교로 따른다.
    // resources는 Close까지 산다. 오류: Ready가 아님 NotReady, 위 Open의 오류.
    Result<void> Open(RenderLaneContext& context, EngineRenderResources& resources,
                      const SharedConstantSlotTable& slots,
                      const RendererGpuMaterialHooks& hooks = {}) noexcept;

    // 캐시 → 장면(회수 handle은 lane Retire) → 풀 순서로 놓는다. 열리지 않았으면 무동작이다.
    void Close(RenderLaneContext& context) noexcept;

    bool IsOpen() const noexcept {
        return scenes_.IsOpen();
    }

    // 장면 프레임 하나를 그린다(LaneSceneRenderer가 보낸 프레임 함수가 부른다). 열리지 않았거나
    // 그래프가 실패하면 Log Error다(그래프 실패는 lane 실패로도 남긴다).
    void Render(RenderFrameContext& context, const SceneFramePacket& packet) noexcept;

    // 그 뒤로 다시 그려야 한다고 알려진 view를 out 뒤에 붙이고 비운다(RendererLaneScenes::
    // ViewsToRedraw). 같은 view가 여러 번 들 수 있다. 아무 스레드에서나 부른다. 오류: out을 늘리지
    // 못함(알림은 남는다).
    Result<void> TakeViewsToRedraw(Array<ViewId>& out) noexcept;

    // 바뀔 때만 그리는 view가 든 프레임(SceneFramePacket::hasPausedViews) 가운데 Render가 끝낸
    // 수다. 그 프레임의 알림을 넣은 뒤에 는다. 아무 스레드에서나 부른다.
    uint64 PausedFramesFinished() const noexcept {
        return pausedFramesFinished_.Load<platform::MemoryOrder::Acquire>();
    }

    const SceneLaneRendererStats& Stats() const noexcept {
        return stats_;
    }

    const Renderer& GetRenderer() const noexcept {
        return scenes_.GetRenderer();
    }

private:
    // 두 Open의 본체다. compiler가 null이면 파이프라인을 미리 만들지 않는다.
    Result<void> OpenWith(RenderLaneContext& context, ShaderSet& shaders, ShaderSet* projectShaders,
                          const SharedConstantSlotTable& slots,
                          const RendererGpuMaterialHooks& hooks,
                          PipelineCompiler* compiler) noexcept;
    void RetireHandles(RenderLaneContext& context) noexcept;
    // 다시 그릴 view를 게임 lane에 알리고 프레임을 끝낸다.
    void FinishViews(const SceneFramePacket& packet) noexcept;

    Allocator& allocator_;
    RendererLaneScenes scenes_;
    UniquePtr<PipelineCache> cache_;
    UniquePtr<GraphResourcePool> pool_;
    Array<RendererSceneOutput> outputs_;
    Array<RenderHandle> retired_;
    SceneLaneRendererStats stats_;
    // 따라가는 엔진 렌더 자원이다(자원 판 Open — 없으면 Open의 집합 그대로).
    EngineRenderResources* resources_ = nullptr;
    platform::Mutex redrawGate_;
    Array<ViewId> viewsToRedraw_;
    platform::Atomic<uint64> pausedFramesFinished_{0};
};

} // namespace rocks::render
