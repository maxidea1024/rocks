#pragma once

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/AnimationGraphSlotShare.h>
#include <AnimationGraph/AnimationGraphStep.h>
#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationNodeMemory.h>
#include <AnimationGraph/AnimationPlaybackRecord.h>
#include <AnimationGraph/AnimationPoseBufferPool.h>
#include <AnimationGraph/AnimationPoseRecord.h>
#include <AnimationGraph/AnimationPoseUpdate.h>
#include <AnimationGraph/AnimationRemainingTime.h>
#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationGraph/AnimationStateWarning.h>
#include <AnimationGraph/AnimationSyncPoint.h>
#include <AnimationGraph/AnimationSyncWarning.h>
#include <AnimationGraph/AnimationValueEvaluator.h>
#include <AnimationRuntime/Blend/AnimationBlendEventHit.h>
#include <AnimationRuntime/ClipEventFilterContext.h>
#include <AnimationRuntime/ClipEventHit.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/QueuedClipEvent.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

class AnimationStateMachineContext;
class AnimationSyncGroups;
class AnimationTransitionRequests;
class AnimationTransitionStack;
class AnimationValueContext;
struct AnimationActiveTransition;
struct AnimationMachineState;
struct AnimationStateMachine;
struct AnimationTransitionRequestOptions;

namespace animation_nodes {

class StateMachineNode;

} // namespace animation_nodes

// 캐릭터 하나가 재생하는 그래프다(Docs/Design/AnimationGraph 14.4절). 갱신에서 시간을 옮기고
// 이벤트와 root motion을 모으고, 평가에서 자세와 커브를 만든다. 갱신만 하고 평가를 건너뛰어도 된다.
//
// 메시 하나에 묶인다. 메시나 그래프가 바뀌면 연결과 인스턴스를 새로 만든다. LOD가 바뀌는 것은
// 평가할 때 주는 본이 바뀔 뿐이라 그대로 쓴다.
//
// 사용 예:
//   AnimationGraphInstance instance(allocator);
//   if (auto ready = instance.Initialize(binding); !ready) { return ready; }
//
//   AnimationGraphStep step;                              // 프레임마다
//   step.deltaSeconds = deltaSeconds;
//   if (auto set = instance.SetParameters(parameters); !set) { return set; }
//   if (auto updated = instance.Update(step); !updated) { return updated; }
//   if (auto evaluated = instance.Evaluate(required, pose, curves); !evaluated) { ... }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 번에 한 스레드만 쓴다. 만들고 지우는 것은
// 게임 스레드에서 한다.
class ROCKS_ANIMATIONGRAPH_API AnimationGraphInstance {
public:
    explicit AnimationGraphInstance(Allocator& allocator) noexcept;

    AnimationGraphInstance(const AnimationGraphInstance&) = delete;
    AnimationGraphInstance& operator=(const AnimationGraphInstance&) = delete;
    ~AnimationGraphInstance() noexcept;

    // binding의 노드마다 상태를 만든다. 다른 함수보다 먼저 한 번만 부른다. 오류: 노드의 create가 낸
    // 오류(할당 실패). 실패하면 이 객체를 버린다.
    //
    // randomSeed는 무작위 재생의 시드다. 같은 시드로 같은 갱신을 하면 결과가 같다. 이벤트의 확률은
    // AnimationGraphEventStep의 난수를 쓴다.
    Result<void> Initialize(SharedPtr<const AnimationGraphBinding> binding,
                            uint64 randomSeed = 0) noexcept;

    // 다음 갱신부터 쓸 파라미터 전체다(AnimationValueEvaluator::SetParameters).
    Result<void> SetParameters(Span<const AnimationValueSlot> values) noexcept {
        return values_.SetParameters(values);
    }

    // 그래프를 갱신하고 재생을 진행한다. 오류: 할당 실패. 그때는 일부만 진행했을 수 있고, 다음
    // 갱신이 성공할 때까지 평가가 실패한다.
    Result<void> Update(const AnimationGraphStep& step) noexcept;

    // 마지막 갱신의 자세와 커브를 쓴다. 갱신한 적이 없으면 참조 pose와 빈 커브다. pose는 required의
    // 평가 목록 칸만 쓴다.
    //
    // options.isQuery면 관성을 뺀 자세를 주고, 다음 갱신과 평가의 결과를 바꾸지 않는다.
    //
    // 오류: 마지막 갱신이 실패했음 NotReady, 할당 실패. 실패하면 pose와 curves는 그대로다.
    // 계약(ROCKS_ASSERT): pose는 연결의 본으로 맞춰 두었다(Pose::Reset).
    Result<void> Evaluate(const RequiredBones& required, Pose& pose, CurveSet& curves,
                          const AnimationGraphEvaluation& options = {}) noexcept;

    // 처음 상태로 되돌린다. 파라미터는 그대로다. 할당하지 않는다.
    void Reset() noexcept;

    // 마지막 갱신에서 나온 이벤트다. source는 클립 자료(AnimationClipData)의 주소다. name이 있는
    // 원소는 상태 기계의 알림이고 source가 없다. 다음 갱신까지 유효하고, 갱신이 실패하면 비어 있다.
    Span<const QueuedClipEvent> Events() const noexcept {
        return events_.View();
    }

    // 마지막 갱신의 root 이동(component 공간)이다. 움직인 재생이 없거나 갱신이 실패했으면
    // 비어 있다. 슬롯의 재생은 들어 있지 않다.
    Optional<Transform3f> RootMotion() const noexcept;

    // 위와 같은 이동의 가중 합이다. 모자란 가중을 채우지 않았으므로 슬롯의 몫을 더할 수 있다.
    const RootMotionAccumulator& BlendedRootMotion() const noexcept {
        return rootMotion_;
    }

    // 마지막으로 성공한 갱신에서 갱신한 슬롯 노드의 슬롯이다. 재생이 없는 슬롯도 들어 있다. 같은
    // 슬롯이 여럿일 수 있고, 그때는 비율을 더한다. 그래프를 갱신하지 않고 컴포지션만 진행한
    // 프레임에도 쓴다.
    Span<const AnimationGraphSlotShare> SlotShares() const noexcept {
        return slotShares_.View();
    }

    // 그래프의 관성 노드가 받지 못해 컴포넌트가 받을 관성 요청이다. 프로필마다 가장 짧은 것 하나만
    // 있다. 받은 뒤 ClearInertialRequests로 비운다. 비우지 않으면 다음 갱신에도 남는다.
    Span<const AnimationInertialRequest> InertialRequests() const noexcept {
        return inertialRequests_.View();
    }

    void ClearInertialRequests() noexcept {
        inertialRequests_.Clear();
    }

    // 컴포지션이 부탁한 관성이 그래프의 관성 노드에 남아 있는지다. 참이면 보이지 않는 캐릭터도
    // 계속 갱신하고 평가한다.
    bool HasCompositionInertia() const noexcept {
        return hasCompositionInertia_;
    }

    // 상태 기계의 지금 상태다. 아직 갱신하지 않았거나 분기점에 머물면 빈 이름이다. 없는 상태 기계면
    // 비어 있다.
    Optional<Name> CurrentState(Name machine) const noexcept;

    // 마지막 갱신에서 상태가 상태 기계 안에서 차지한 비율이다. 없는 상태 기계나 상태면 비어 있다.
    Optional<float> StateWeight(Name machine, Name state) const noexcept;

    // 지금 상태에 머문 시간(초)이다. 없는 상태 기계면 비어 있다.
    Optional<double> StateSeconds(Name machine) const noexcept;

    // 모든 상태 기계에 전이를 부탁한다(17.2절). 조건의 TransitionRequested 노드가 읽는다.
    // worldSeconds는 AnimationGraphStep::worldSeconds와 같은 시계의 지금 시각이다. 오류: 빈 이름,
    // 0 이하이거나 유한하지 않은 lifetime은 InvalidArgument. 그때 아무 데도 넣지 않는다.
    Result<void> RequestTransition(Name name, const AnimationTransitionRequestOptions& options,
                                   double worldSeconds) noexcept;

    // 그 이름의 요청을 모두 지운다. 빈 이름이면 전부다.
    void ClearTransitionRequests(Name name = Name()) noexcept;

    // 마지막 갱신에서 바뀐 상태다. 일어난 순서다. 이벤트를 모으지 않는 갱신에서도 모은다. 갱신이
    // 실패하면 지우지 않고 다음에 성공한 갱신의 것과 함께 준다.
    Span<const AnimationStateChange> StateChanges() const noexcept {
        return stateChanges_.View();
    }

    // 상태 기계가 알리는 것이다. 유효 기간은 StateChanges와 같다.
    Span<const AnimationStateWarning> StateWarnings() const noexcept {
        return stateWarnings_.View();
    }

    // 마지막 갱신이 끝났을 때 동기 그룹이 있는 지점이다(18.8절). 그 갱신에 그룹에 든 재생이
    // 없었으면 비어 있다. passed는 다음 갱신이나 Reset까지 유효하다.
    Optional<AnimationSyncPoint> SyncGroup(Name group) const noexcept;

    // 동기 그룹이 알리는 것이다. 유효 기간은 StateChanges와 같다.
    Span<const AnimationSyncWarning> SyncWarnings() const noexcept {
        return syncWarnings_.View();
    }

    // 앞의 호출 뒤로 0으로 나누기 같은 잘못된 계산이 있었는지 알리고 표시를 지운다.
    bool TakeInvalidValue() noexcept {
        return values_.TakeInvalid();
    }

    // 평가에 쓰는 버퍼다. 진단과 시험이 수를 본다.
    const AnimationPoseBufferPool& Buffers() const noexcept {
        return buffers_;
    }

private:
    friend class AnimationEvaluateContext;
    friend class AnimationStateMachineContext;
    friend class AnimationTransitionStack;
    friend class AnimationUpdateContext;
    friend class AnimationValueContext;

    // 평가할 것이 있는지다.
    enum class Status : uint8 {
        NeverUpdated,
        Ready,
        UpdateFailed
    };

    const AnimationGraphProgram& Program() const noexcept {
        return *binding_->Data().program;
    }

    void* State(const AnimationPoseNode& pose) const noexcept {
        return states_.At(pose.stateOffset);
    }

    // --- 갱신 ---
    Result<void> UpdateGraph() noexcept;
    Result<void> UpdateNode(uint32 node) noexcept;
    void ResetNode(uint32 node) noexcept;
    // 상태 기계마다의 전이 요청을 만든 때로 되돌린다.
    void ResetTransitionRequests() noexcept;
    // from의 가중에 비율을 곱해 node를 갱신하게 한다.
    void RequestPose(uint32 from, uint32 node, float weight,
                     const AnimationPoseUpdate& options) noexcept;
    bool IsRestarted(uint32 node) const noexcept;
    // from에서 출력 쪽으로 올라가며 받을 노드에 요청을 준다.
    Result<void> RequestInertialBlend(uint32 from,
                                      const AnimationInertialRequest& request) noexcept;
    Result<void> AddInertialRequest(const AnimationInertialRequest& request) noexcept;

    // --- 상태 기계 ---
    struct FoundState {
        const animation_nodes::StateMachineNode* node = nullptr;
        const AnimationStateMachine* machine = nullptr;
        uint32 state = 0;
    };

    // 이름이 비어 있으면 condition 번호의 상태 기계다. 없으면 nullptr이다.
    const AnimationMachineNode* FindMachine(Name name, uint32 condition) const noexcept;
    animation_nodes::StateMachineNode&
    MachineState(const AnimationMachineNode& machine) const noexcept;
    // state가 비어 있으면 지금 상태다.
    Optional<FoundState> FindState(Name machine, Name state, uint32 condition) const noexcept;
    // 상태 기계에서 진행 중인 그 전이 가운데 가장 새것이다. 없으면 nullptr이다.
    const AnimationActiveTransition* FindActiveTransition(uint32 machine,
                                                          uint32 transition) const noexcept;
    AnimationRemainingTime RemainingTime(const AnimationMachineState& state,
                                         uint64 enteredUpdate) const noexcept;

    // --- 진행 ---
    Result<void> Advance() noexcept;
    // 노드에서 한 재생이 차지하는 이벤트의 가중과 root motion의 비율이다.
    struct PlaybackShare {
        float weight = 0.0f;
        float rootMotion = 0.0f;
        bool inactive = false;
    };

    // 시간을 옮긴 재생에서 남은 시간, root motion, 이벤트를 뽑는다.
    Result<void> CollectClip(const AnimationClipPlayback& playback,
                             AnimationPoseRecord& record) noexcept;
    Result<void> CollectBlend(const AnimationBlendPlayback& playback,
                              AnimationPoseRecord& record) noexcept;
    ClipEventFilterContext EventFilter(const PlaybackShare& share) const noexcept;
    bool ExtractsRootMotion(const PlaybackShare& share) const noexcept;

    // --- 평가 ---
    bool IsEvaluated(uint32 node) const noexcept;
    void CountReaders() noexcept;
    Result<void> EvaluateNodes(const RequiredBones& required,
                               const AnimationGraphEvaluation& options) noexcept;
    Result<void> EvaluateNode(uint32 node, const RequiredBones& required,
                              const AnimationGraphEvaluation& options) noexcept;
    Result<void> SizeWorkPose(Array<Transform3f>& pose) noexcept;

    Allocator& allocator_;
    SharedPtr<const AnimationGraphBinding> binding_;
    AnimationNodeMemory states_;
    uint64 randomSeed_ = 0;
    // 상태를 만든 노드의 수다. 이 앞의 것만 지운다.
    uint32 createdNodes_ = 0;
    AnimationValueEvaluator values_;
    Array<AnimationPoseRecord> records_;

    AnimationGraphStep step_;
    // 이번 갱신과 마지막으로 성공한 갱신의 번호다. 64 bit라 돌지 않는다.
    uint64 update_ = 0;
    uint64 succeeded_ = 0;
    // 만들거나 되돌린 뒤로 성공한 갱신이 있는지다.
    bool hasSucceeded_ = false;
    Status status_ = Status::NeverUpdated;
    Array<AnimationPlaybackRecord> playbacks_;
    // Initialize가 만든다.
    UniquePtr<AnimationSyncGroups> syncGroups_;
    Array<QueuedClipEvent> events_;
    Array<AnimationStateChange> stateChanges_;
    Array<AnimationStateWarning> stateWarnings_;
    Array<AnimationSyncWarning> syncWarnings_;
    // 상태 기계가 조건을 계산하는 동안만 그 상태 기계의 요청을 가리킨다.
    AnimationTransitionRequests* askedRequests_ = nullptr;
    Array<ClipEventHit> clipHits_;
    Array<AnimationBlendEventHit> blendHits_;
    RootMotionAccumulator rootMotion_;
    Array<AnimationGraphSlotShare> slotShares_;
    // 갱신하는 동안 모은다. 성공하면 slotShares_와 바꾼다.
    Array<AnimationGraphSlotShare> nextSlotShares_;
    Array<AnimationInertialRequest> inertialRequests_;
    // 지금까지 나온 관성 요청의 수다. AnimationPoseRecord::inertialRequest가 쓴다.
    uint64 inertialRequestCount_ = 0;
    // 갱신하는 동안 next에 모으고 성공하면 옮긴다.
    bool hasCompositionInertia_ = false;
    bool nextCompositionInertia_ = false;

    AnimationPoseBufferPool buffers_;
    // 마지막 평가의 커브다. 값 노드가 다음 갱신에서 읽는다.
    CurveSet poseCurves_;
    // 노드 하나를 평가하는 동안만 쓴다.
    Array<Transform3f> component_;
    Array<Transform3f> baseLocal_;
    Array<Transform3f> workPose_;
    CurveSet baseCurves_;
};

} // namespace rocks
