#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <RenderTrace/RenderTraceResult.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/SceneSurfaceMaterialTrace.h>

namespace rocks {

// 요청 하나의 답을 받는 함수다.
using RenderTraceDelegate = Delegate<void(const RenderTraceResult&)>;

// 광선이 맞은 메시 표면의 물리 재질을 머티리얼 그래프에 묻는다(Docs/Design/MaterialSystem 21.8절,
// UE FRenderTraceQueue). 머티리얼의 RenderTrace.PhysicalMaterialOutput 노드가 그 자리에서 내는
// 값이 가장 큰 물리 재질이 답이다. 텍스처나 정점 색으로 재질을 섞은 바닥에서 발소리를 고르는 일에
// 쓴다. GPU가 그리고 읽으므로 답은 몇 프레임 뒤에 온다. 게임과 Tryout World에 있다.
//
// 사용 예(물리 trace가 맞은 바닥의 재질로 발소리 내기):
//   auto* traces = world.GetSubsystem<RenderTraceSubsystem>();
//   if (traces == nullptr || !RenderTraceSubsystem::IsEnabled()) {
//       PlayFootstep(hit.surfaceType);   // 물리 모양의 재질을 쓴다
//       return;
//   }
//
//   auto request = traces->TraceComponents(
//       {.components = Span<const ObjectHandle>(&hit.component, 1),
//        .start = hit.traceStart,
//        .direction = hit.traceEnd - hit.traceStart},
//       RenderTraceDelegate::CreateLambda(
//           [world = &world, self = Handle()](const RenderTraceResult& result) noexcept {
//               if (result.error == ErrorCode::None && result.hit) {
//                   (void)world->With<Footsteps>(self, [&](Footsteps& feet) noexcept {
//                       feet.Play(result.surfaceType);
//                   });
//               }
//           }));
//
// - 기본은 꺼져 있다. 프로젝트가 콘솔 변수 render_trace.enabled를 켠다.
// - 같은 World에서 RenderSceneSubsystem::TakeSurfaceMaterialTrace를 직접 부르면 안 된다. 이
//   subsystem이 받을 답을 가로챈다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_RENDERTRACE_API RenderTraceSubsystem final : public WorldSubsystem {
public:
    explicit RenderTraceSubsystem(Allocator& allocator) noexcept;
    ~RenderTraceSubsystem() noexcept override;

    // World::Initialize에 넘기는 타입 항목이다. 엔진은 모듈이 올린다.
    static WorldSubsystemType Type() noexcept;

    // 요청을 받는지다(render_trace.enabled).
    static bool IsEnabled() noexcept;

    // 광선 하나를 청하고 번호를 준다. 취소하지 않으면 onDone을 꼭 한 번 부른다. 답은 이 World의
    // Tick에서 오고, 이 함수 안에서는 부르지 않는다. 멈춘 World에서는 다시 움직일 때 온다. onDone
    // 안에서 다시 청하거나 취소해도 된다. World가 끝나면 남은 요청을 버리고 부르지 않는다.
    //
    // 오류: render_trace.enabled가 꺼졌으면 Unsupported(World마다 처음 한 번 Warning), 묶지 않은
    // onDone InvalidArgument, 렌더 연결이 없거나(전용 서버) World가 끝나면 NotFound, 그 밖은
    // RenderSceneSubsystem::RequestSurfaceMaterialTrace의 오류.
    Result<uint32> TraceComponents(const SceneSurfaceMaterialTrace& wanted,
                                   RenderTraceDelegate onDone) noexcept;

    // 요청을 버린다. onDone을 부르지 않는다. 모르는 번호면 무동작이다.
    void Cancel(uint32 request) noexcept;

    // 아직 답하지 않은 요청 수다.
    usize PendingCount() const noexcept {
        return pending_.Size();
    }

    Result<void> Initialize(World& world) noexcept override;
    void OnWorldEndPlay(World& world) noexcept override;
    void PreDeinitialize(World& world) noexcept override;
    void OnTick(World& world, const TickContext& context) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

private:
    struct Pending {
        uint32 request = 0;
        RenderTraceDelegate onDone;
    };

    // 요청 번호의 자리를 뺀다. 모르는 번호면 거짓이다.
    bool RemovePending(uint32 request, RenderTraceDelegate& onDone) noexcept;
    // 남은 요청을 버리고 새 요청을 받지 않는다.
    void Close() noexcept;

    World* world_ = nullptr;
    Array<Pending> pending_;
    bool isDisabledReported_ = false;
};

} // namespace rocks

// 다른 모듈이 GetSubsystem으로 찾는다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::RenderTraceSubsystem, ROCKS_RENDERTRACE_API)
