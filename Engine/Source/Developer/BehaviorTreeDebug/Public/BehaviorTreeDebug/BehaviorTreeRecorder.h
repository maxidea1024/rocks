#pragma once

#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepObserver.h>
#include <Base/Types.h>
#include <BehaviorTreeDebug/BehaviorTreeBreakpoint.h>
#include <BehaviorTreeDebug/BehaviorTreeBreakpointHit.h>
#include <BehaviorTreeDebug/BehaviorTreeRecorderOptions.h>
#include <BehaviorTreeDebug/BehaviorTreeTimeline.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

// behavior tree의 단계를 기억에 남기고 중단점을 본다(Docs/Design/AiRuntime 17.3절).
//
// 사용 예(Tryout World를 보는 편집기):
//   BehaviorTreeRecorder recorder(allocator);
//   recorder.onBreakpoint = Delegate<void(const BehaviorTreeBreakpointHit&)>::CreateLambda(
//       [&world](const BehaviorTreeBreakpointHit&) noexcept { world.SetDebugPaused(true); });
//   auto* debug = world.GetSubsystem<BehaviorTreeDebugSubsystem>();
//   if (debug != nullptr && !debug->AddObserver(recorder)) { ... }
//   BehaviorTreeDebugger view(recorder);
//
// World가 끝난 뒤에도 기록은 볼 수 있다. 기록한 단계는 Engine에 준 allocator의 메모리라 그
// allocator보다 먼저 사라지거나 Clear해야 한다. 스레드: World의 게임 스레드에서만 쓴다.
class ROCKS_BEHAVIORTREEDEBUG_API BehaviorTreeRecorder final : public BehaviorTreeStepObserver {
public:
    explicit BehaviorTreeRecorder(Allocator& allocator,
                                  const BehaviorTreeRecorderOptions& options = {}) noexcept;
    ~BehaviorTreeRecorder() noexcept override;

    BehaviorTreeRecorder(const BehaviorTreeRecorder&) = delete;
    BehaviorTreeRecorder& operator=(const BehaviorTreeRecorder&) = delete;

    // component마다의 기록이다. 단계가 올 때마다 바뀐다.
    Span<const BehaviorTreeTimeline> Timelines() const noexcept {
        return timelines_.View();
    }

    // component의 기록이다. 없으면 nullptr이다. 다음 단계가 올 때까지 유효하다.
    const BehaviorTreeTimeline* Find(ObjectHandle component) const noexcept;

    // 메모리가 없어 남기지 못한 단계의 수다. 상한을 넘어 버린 것은 세지 않는다.
    uint64 LostSteps() const noexcept {
        return lostSteps_;
    }

    // 기록을 비운다. 중단점은 남는다.
    void Clear() noexcept;

    // --- 중단점 ---

    // 이미 있으면 그대로 성공이다. 오류: 할당 실패.
    Result<void> AddBreakpoint(const BehaviorTreeBreakpoint& breakpoint) noexcept;
    // 없으면 거짓이다.
    bool RemoveBreakpoint(const BehaviorTreeBreakpoint& breakpoint) noexcept;
    void ClearBreakpoints() noexcept;

    Span<const BehaviorTreeBreakpoint> Breakpoints() const noexcept {
        return breakpoints_.View();
    }

    // 이 component의 중단점만 본다. null이면 모든 component다.
    void SetBreakpointComponent(ObjectHandle component) noexcept {
        breakpointComponent_ = component;
    }

    // 맞은 중단점이다. 없으면 nullptr이다. ClearHit까지 뒤에 맞은 것은 무시한다.
    const BehaviorTreeBreakpointHit* Hit() const noexcept {
        return hit_.HasValue() ? &*hit_ : nullptr;
    }

    // 다시 중단점을 본다. 멈춘 World를 이어 돌릴 때 부른다.
    void ClearHit() noexcept {
        hit_.Reset();
    }

    // 중단점이 맞은 단계를 기록한 뒤 부른다. 실행기 안이므로 World를 멈추라고 청하기만 하고 tree를
    // 부르거나 기록을 비우지 않는다.
    Delegate<void(const BehaviorTreeBreakpointHit&)> onBreakpoint;

    void OnBehaviorTreeStep(const BehaviorTreeComponent& tree,
                            const SharedPtr<const BehaviorTreeStep>& step) noexcept override;

private:
    // component의 기록을 찾거나 만든다. 새로 만들면 상한을 넘은 것을 버린다.
    Result<BehaviorTreeTimeline*> TimelineOf(const BehaviorTreeComponent& tree) noexcept;
    BehaviorTreeTimeline* FindMutable(ObjectHandle component) noexcept;
    // component 하나가 가질 수 있는 단계 수다.
    usize StepLimit() const noexcept;
    void DropOldest() noexcept;
    // previous는 그 component의 앞 단계다. 없으면 null이다.
    void CheckBreakpoints(ObjectHandle component, const BehaviorTreeStep* previous,
                          const BehaviorTreeStep& step) noexcept;

    Allocator* allocator_;
    BehaviorTreeRecorderOptions options_;
    Array<BehaviorTreeTimeline> timelines_;
    Array<BehaviorTreeBreakpoint> breakpoints_;
    Optional<BehaviorTreeBreakpointHit> hit_;
    ObjectHandle breakpointComponent_;
    uint64 lostSteps_ = 0;
};

} // namespace rocks
