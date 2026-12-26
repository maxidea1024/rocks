#pragma once

#include "AnimationStateMachine.h"

#include <AnimationGraph/AnimationRemainingTime.h>
#include <AnimationGraph/AnimationStateWarning.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class AnimationGraphInstance;
class AnimationTransitionRequests;
class AnimationUpdateContext;

// 상태 기계 노드가 갱신하는 동안 인스턴스에서 읽고 쓰는 것이다(Docs/Design/AnimationGraph
// 16.7–16.10절). 게임의 노드에는 주지 않는다.
class AnimationStateMachineContext {
public:
    AnimationStateMachineContext(AnimationUpdateContext& update,
                                 const AnimationStateMachine& machine) noexcept;

    // 이번 갱신의 번호다. 1 이상이다.
    uint64 UpdateNumber() const noexcept;
    // 마지막으로 성공한 갱신의 번호다. 0은 없음이다.
    uint64 LastSucceededUpdate() const noexcept;
    // 인스턴스를 만들거나 되돌린 뒤로 성공한 갱신이 없는지다.
    bool IsFirstUpdate() const noexcept;
    double WorldSeconds() const noexcept;
    // 이번 갱신이 다루는 월드 시간(초)이다.
    double WorldDeltaSeconds() const noexcept;

    // 조건을 새로 계산한다. 조건이 전이 요청을 물으면 requests에서 찾는다.
    bool IsTrue(const AnimationCondition& condition,
                AnimationTransitionRequests& requests) noexcept;

    // 앞 갱신에서 그 그룹이 쓸 수 있는 지점에 있었는지다(18.8절).
    bool IsSyncGroupUsable(Name group) const noexcept;

    // 앞 갱신이 끝났을 때의 남은 시간이다. enteredUpdate는 상태에 들어간 갱신의 번호다.
    AnimationRemainingTime RemainingTime(const AnimationMachineState& state,
                                         uint64 enteredUpdate) const noexcept;

    // 이름이 비어 있거나 이벤트를 모으지 않는 갱신이면 아무것도 하지 않는다. 오류: 할당 실패.
    Result<void> Notify(Name event) noexcept;
    Result<void> RecordChange(Name previous, Name next) noexcept;
    Result<void> Warn(AnimationStateWarningKind kind) noexcept;

private:
    AnimationGraphInstance& instance_;
    const AnimationStateMachine& machine_;
};

} // namespace rocks
