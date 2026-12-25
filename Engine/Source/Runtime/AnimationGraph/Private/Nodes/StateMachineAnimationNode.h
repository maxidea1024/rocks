#pragma once

#include "../AnimationStateMachine.h"
#include "../AnimationTransitionRequests.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

class AnimationEvaluateContext;
class AnimationGraphBinding;
class AnimationStateMachineContext;
class AnimationUpdateContext;

} // namespace rocks

namespace rocks::animation_nodes {

// 상태 기계 노드의 상태다(Docs/Design/AnimationGraph 16.9절, UE FAnimNode_StateMachine). 필요한
// 자리는 Create에서 모두 잡고, 갱신은 스스로 할당하지 않는다.
class StateMachineNode {
public:
    using Settings = AnimationStateMachine;

    explicit StateMachineNode(Allocator& allocator) noexcept
        : states_(allocator), search_(allocator), requests_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& machine) noexcept;
    void Reset() noexcept;
    Result<void> Update(AnimationUpdateContext& update, const Settings& machine) noexcept;
    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings& machine) noexcept;

    static bool MakesInertialRequests(const Settings& machine) noexcept;

    // 처음 상태로 돌아간 뒤 갱신했는지다. 거짓이면 아래의 값은 모두 0이다.
    bool HasStarted() const noexcept {
        return started_;
    }

    uint32 CurrentState() const noexcept {
        return current_;
    }

    // 지금 상태에 머문 시간이다.
    double Seconds() const noexcept {
        return seconds_;
    }

    // 마지막 갱신에서 상태가 차지한 비율이다.
    float Weight(uint32 state) const noexcept {
        return states_[state].weight;
    }

    // 상태에 마지막으로 들어간 갱신의 번호다. 0은 없음이다.
    uint64 EnteredUpdate(uint32 state) const noexcept {
        return states_[state].entered;
    }

    // 이 상태 기계에 온 전이 요청이다.
    AnimationTransitionRequests& Requests() noexcept {
        return requests_;
    }

private:
    // 상태 하나의 기억이다.
    struct StateRecord {
        double enteredWorldSeconds = 0.0;
        uint64 entered = 0;
        // 전이가 끝났을 때 아직 섞기에 남아 있던 마지막 갱신의 번호다.
        uint64 blended = 0;
        // 이 상태를 마지막으로 만난 찾기의 번호다. 한 번의 찾기에서 두 번 다루지 않게 한다.
        uint64 searched = 0;
        float weight = 0.0f;
        // 가중이 0보다 커진 뒤로 아직 사라지지 않았다.
        bool visible = false;
    };

    // 진행 중인 전이다. 오래된 것이 앞이다.
    struct ActiveTransition {
        uint32 from = 0;
        uint32 to = 0;
        uint32 transition = 0;
        double elapsed = 0.0;
        // 줄인 뒤의 섞는 시간이다.
        double seconds = 0.0;
        float alpha = 0.0f;
    };

    // 분기점을 지나는 찾기의 한 단계다.
    struct SearchStep {
        uint32 state = 0;
        // 다음에 볼 전이의 순서다.
        uint32 next = 0;
        // 이 분기점으로 들어온 전이와, 그 조건들이 읽은 요청이다. 첫 단계에는 뜻이 없다.
        uint32 transition = 0;
        uint64 asked = 0;
    };

    struct FoundTransition {
        uint32 transition = 0;
        // 자동 전이가 늦은 시간(초)이다.
        double lateSeconds = 0.0;
        // 조건이 읽은 요청이다.
        uint64 asked = 0;
    };

    using Context = AnimationStateMachineContext;

    // --- 전이 찾기 ---
    Optional<FoundTransition> FindTransition(AnimationUpdateContext& update, Context& context,
                                             const Settings& machine) noexcept;
    // 목적지로 가도 되는지다. 분기점의 조건은 보지 않는다.
    bool IsReady(AnimationUpdateContext& update, Context& context, const Settings& machine,
                 const AnimationMachineTransition& transition, double& lateSeconds) noexcept;

    // --- 전이하기 ---
    Result<void> EnterFirstState(AnimationUpdateContext& update, Context& context,
                                 const Settings& machine) noexcept;
    // blends가 거짓이면 섞지 않고 바로 바꾼다. 전이의 알림과 관성도 없다.
    Result<void> Follow(AnimationUpdateContext& update, Context& context, const Settings& machine,
                        const FoundTransition& found, bool blends) noexcept;
    void Enter(AnimationUpdateContext& update, Context& context, const Settings& machine,
               uint32 state) noexcept;
    // 방금 찾은 길의 조건들이 읽은 요청을 쓴 것으로 친다.
    void UseRequests(const FoundTransition& found) noexcept;
    // 새 전이가 섞을 시간이다.
    double BlendSeconds(const AnimationMachineTransition& transition,
                        double lateSeconds) const noexcept;

    // --- 섞기 ---
    void ComputeWeights(const AnimationGraphBinding& binding, const Settings& machine) noexcept;
    void RemoveOldest(uint32 count) noexcept;
    // 끝난 전이를 지우고 알린다.
    Result<void> Finish(Context& context, const Settings& machine) noexcept;
    void UpdateInputs(AnimationUpdateContext& update, const Settings& machine) noexcept;

    Array<StateRecord> states_;
    // 찾기의 스택이다. 분기점의 수보다 하나 많은 자리를 잡아 둔다.
    Array<SearchStep> search_;
    AnimationTransitionRequests requests_;
    uint64 searchCount_ = 0;
    ActiveTransition active_[AnimationMaxActiveTransitions];
    uint32 activeCount_ = 0;
    uint32 current_ = 0;
    double seconds_ = 0.0;
    bool started_ = false;
    // 처음 상태에 들어갔지만 끝까지 성공하지 못한 갱신의 번호다. 0은 없음이다.
    uint64 entering_ = 0;
    // 전이를 지웠으므로 사라진 상태가 있을 수 있다.
    bool removed_ = false;
    // 경고는 한 번만 낸다. 처음 상태로 되돌려도 남는다.
    bool warnedBlocked_ = false;
    bool warnedTooMany_ = false;
    bool warnedRequests_ = false;
};

} // namespace rocks::animation_nodes
