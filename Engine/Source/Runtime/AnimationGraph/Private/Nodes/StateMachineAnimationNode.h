#pragma once

#include "../AnimationActiveTransition.h"
#include "../AnimationStateMachine.h"
#include "../AnimationTransitionRequests.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

class AnimationAttributeBlender;
class AnimationBindContext;
class AnimationEvaluateContext;
class AnimationGraphBinding;
class AnimationStateMachineContext;
class AnimationTransitionStack;
class AnimationUpdateContext;
class PoseChannels;
struct PoseBlendProfile;

} // namespace rocks

namespace rocks::animation_nodes {

// 상태 기계의 전이가 쓰는 본별 프로필이다. 메시마다 한 번 찾는다.
class StateMachineShared {
public:
    explicit StateMachineShared(Allocator& allocator) noexcept : profiles_(allocator) {
    }

    // 메시에 없는 프로필은 이름마다 한 번 알리고 없는 것으로 본다.
    Result<void> Bind(AnimationBindContext& context, const AnimationStateMachine& machine) noexcept;

    // 본마다 다르게 섞는 전이가 있는지다.
    bool HasProfiles() const noexcept {
        return !profiles_.IsEmpty();
    }

    // 없으면 nullptr이다.
    const PoseBlendProfile* Profile(uint32 transition) const noexcept {
        return profiles_.IsEmpty() ? nullptr : profiles_[transition];
    }

private:
    // 전이마다 하나다. 프로필을 쓰는 전이가 없으면 비어 있다.
    Array<const PoseBlendProfile*> profiles_;
};

// 상태 기계 노드의 상태다(Docs/Design/AnimationGraph 16.9절, UE FAnimNode_StateMachine). 필요한
// 자리는 Create에서 모두 잡고, 갱신은 스스로 할당하지 않는다.
class StateMachineNode {
public:
    using Settings = AnimationStateMachine;
    using Shared = StateMachineShared;

    explicit StateMachineNode(Allocator& allocator) noexcept
        : states_(allocator), search_(allocator), requests_(allocator), boneWeights_(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          paths_(allocator)
#endif
    {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& machine,
                        const Shared& shared) noexcept;
    // 지금까지 온 요청은 다음 갱신이 버린다. 인스턴스의 첫 갱신이면 남긴다(17.2절).
    void Reset() noexcept;
    Result<void> Update(AnimationUpdateContext& update, const Settings& machine,
                        const Shared& shared) noexcept;
    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings& machine,
                          const Shared& shared) noexcept;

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

    // 진행 중인 그 전이 가운데 가장 새것이다. 없으면 nullptr이다.
    const AnimationActiveTransition* NewestActive(uint32 transition) const noexcept;

    // 진행 중인 전이다. 오래된 것이 앞이다.
    Span<const AnimationActiveTransition> ActiveTransitions() const noexcept {
        return Span<const AnimationActiveTransition>(active_, activeCount_);
    }

    // ActiveTransitions의 index가 지나온 전이다. 분기점을 거친 순서이고 마지막이 그 전이다. 편집기
    // 자료가 없으면 마지막만 있다.
    Span<const uint32> ActivePath(uint32 index) const noexcept;
    // 지금 상태로 들어올 때 지나온 전이다. 처음 상태나
    // ForceState가 정한 상태에 있거나 편집기 자료가 없으면 비어 있다.
    Span<const uint32> LastPath() const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 번호가 update인 갱신에 섞지 않고 state로 들어가게 한다(21.7.4절). 다른 갱신이 먼저 오면
    // 버린다. 분기점은 줄 수 없다.
    void ForceState(uint32 state, uint64 update) noexcept {
        forcedState_ = state;
        forcedUpdate_ = update;
    }
#endif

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
                        const Shared& shared, const FoundTransition& found, bool blends) noexcept;
    void Enter(AnimationUpdateContext& update, Context& context, const Settings& machine,
               uint32 state) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 섞지 않고 state로 간다. 오류: 할당 실패. 그때 상태는 그대로다.
    Result<void> EnterForcedState(AnimationUpdateContext& update, Context& context,
                                  const Settings& machine, uint32 state) noexcept;
    // paths_의 row번째 자리다.
    uint32* PathRow(uint32 row) noexcept {
        return paths_.Data() + static_cast<usize>(row) * pathLimit_;
    }

    // 방금 찾은 길을 row번째 자리에 적는다.
    void RecordPath(uint32 row, const FoundTransition& found) noexcept;
#endif
    // 방금 찾은 길의 조건들이 읽은 요청을 쓴 것으로 친다.
    void UseRequests(const FoundTransition& found) noexcept;
    // 새 전이가 섞을 시간이다.
    double BlendSeconds(const AnimationMachineTransition& transition,
                        double lateSeconds) const noexcept;

    // --- 섞기 ---
    void ComputeWeights(const AnimationGraphBinding& binding, const Settings& machine) noexcept;
    void RemoveOldest(uint32 count) noexcept;
    // 끝난 전이를 지우고 알린다. isForced면 전이 없이 지금 상태에 다 들어온 것이다.
    Result<void> Finish(Context& context, const Settings& machine, bool isForced) noexcept;
    void UpdateInputs(AnimationUpdateContext& update, const Settings& machine) noexcept;
    // index보다 뒤에 같은 전이가 또 있는지다.
    bool IsRepeated(uint32 index) const noexcept;
    // 지금까지의 결과에 목적지 상태의 자세와 커브와 속성을 섞는다.
    Result<void> BlendTransition(AnimationEvaluateContext& context, const Settings& machine,
                                 const Shared& shared, const AnimationActiveTransition& active,
                                 AnimationTransitionStack& stack) noexcept;
    // first에서 second로 섞는다. out은 first와 같은 버퍼여도 된다.
    void BlendPoses(const AnimationEvaluateContext& context, const Settings& machine,
                    const Shared& shared, const AnimationActiveTransition& active,
                    Span<const Transform3f> first, Span<const Transform3f> second,
                    Span<Transform3f> out) noexcept;
    // 커브와 속성을 first에서 second로 alpha만큼 섞는다. byBone이면 속성은 BlendPoses가
    // boneWeights_에 적은 가중으로 섞는다. out은 first여도 된다.
    Result<void> BlendChannels(AnimationAttributeBlender& blender, bool byBone, float alpha,
                               const PoseChannels& first, const PoseChannels& second,
                               PoseChannels& out) noexcept;

    Array<StateRecord> states_;
    // 찾기의 스택이다. 분기점의 수보다 하나 많은 자리를 잡아 둔다.
    Array<SearchStep> search_;
    AnimationTransitionRequests requests_;
    // 평가하는 동안만 쓴다. 본별 프로필을 쓰는 전이가 있을 때만 본 수만큼 있다.
    Array<float> boneWeights_;
    uint64 searchCount_ = 0;
    // 진행 중인 전이다. 오래된 것이 앞이다.
    AnimationActiveTransition active_[AnimationMaxActiveTransitions];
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

#if ROCKS_WITH_EDITOR_DATA
    // 진행 중인 전이마다, 그리고 마지막으로 탄 전이의 길이 한 줄씩이다. 길 하나는 pathLimit_까지다.
    static constexpr uint32 LastPathRow = AnimationMaxActiveTransitions;
    Array<uint32> paths_;
    uint32 pathCounts_[AnimationMaxActiveTransitions + 1] = {};
    uint32 pathLimit_ = 0;
    // ForceState가 정한다. 0은 없음이다.
    uint64 forcedUpdate_ = 0;
    uint32 forcedState_ = 0;
#endif
};

} // namespace rocks::animation_nodes
