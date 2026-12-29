#pragma once

#include "AnimationFoundState.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationNodeMemory.h>
#include <AnimationGraph/AnimationPoseRecord.h>
#include <AnimationGraph/AnimationPoseUpdate.h>
#include <AnimationGraph/AnimationRemainingTime.h>
#include <AnimationGraph/AnimationValueEvaluator.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class AnimationGraphInstance;
class AnimationTransitionRequests;
struct AnimationActiveTransition;
struct AnimationMachineState;
struct AnimationStateMachine;
struct AnimationLayerResult;
struct AnimationTransitionRequestOptions;

// 실행 단위의 수와, 한 갱신에 그 노드들이 적을 재생의 수다.
struct AnimationUnitTotals {
    usize units = 0;
    usize playbacks = 0;

    void Add(const AnimationUnitTotals& other) noexcept {
        units += other.units;
        playbacks += other.playbacks;
    }

    void Remove(const AnimationUnitTotals& other) noexcept {
        units -= other.units;
        playbacks -= other.playbacks;
    }
};

namespace animation_nodes {

class StateMachineNode;

} // namespace animation_nodes

// 그래프 하나의 실행 상태다(Docs/Design/AnimationGraph 19.5절): 연결, 노드의 상태, 값, 노드마다의
// 기록. 캐릭터 하나에 하나인 것(재생 목록, 동기 그룹, 이벤트, pose 버퍼)은 인스턴스가 갖는다.
//
// 부르는 노드마다 안쪽 단위가 하나 있다. 이 단위가 갖고, 갱신과 평가에서 그 노드의 차례에 부른다.
//
// 노드의 문맥은 단위와 노드의 번호를 갖는다. 그래서 노드는 자기가 어느 그래프에 있는지 모른다.
//
// 수명: 인스턴스가 만들고 지운다. 만든 뒤에는 옮기지 않는다.
class AnimationGraphUnit {
public:
    AnimationGraphUnit(Allocator& allocator, AnimationGraphInstance& instance) noexcept;

    AnimationGraphUnit(const AnimationGraphUnit&) = delete;
    AnimationGraphUnit& operator=(const AnimationGraphUnit&) = delete;
    ~AnimationGraphUnit() noexcept;

    // 노드마다 상태를 만들고, 부르는 노드마다 안쪽 단위를 만든다. 다른 함수보다 먼저 한 번만
    // 부른다. 오류: 노드의 create가 낸 오류(할당 실패). 실패하면 이 객체를 버린다.
    Result<void> Initialize(SharedPtr<const AnimationGraphBinding> binding,
                            uint64 randomSeed) noexcept;
    // 주 그래프의 경로다. Initialize보다 먼저 부른다. 안쪽 단위의 경로는 스스로 잇는다.
    void SetPath(Name path) noexcept {
        path_ = path;
    }

    // 처음 상태로 되돌린다. 안쪽 단위는 되돌리지 않는다. 파라미터는 그대로다.
    void Reset() noexcept;

    AnimationGraphInstance& Instance() const noexcept {
        return instance_;
    }

    const AnimationGraphBinding& Binding() const noexcept {
        return *binding_;
    }

    const SharedPtr<const AnimationGraphBinding>& SharedBinding() const noexcept {
        return binding_;
    }

    const AnimationGraphProgram& Program() const noexcept {
        return *binding_->Data().program;
    }

    AnimationValueEvaluator& Values() noexcept {
        return values_;
    }

    const AnimationValueEvaluator& Values() const noexcept {
        return values_;
    }

    AnimationPoseRecord& Record(uint32 node) noexcept {
        return records_[node];
    }

    const AnimationPoseRecord& Record(uint32 node) const noexcept {
        return records_[node];
    }

    // 상태가 있는 노드의 상태다.
    const void* NodeState(uint32 node) const noexcept {
        return State(Program().Poses()[node]);
    }

    uint64 RandomSeed() const noexcept {
        return randomSeed_;
    }

    // 부르는 노드의 이름을 이은 경로다. 주 그래프면 빈 이름이다.
    Name Path() const noexcept {
        return path_;
    }

    // 이 단위를 부르는 노드가 있는 단위와 그 노드의 번호다. 주 그래프면 nullptr이다.
    const AnimationGraphUnit* Outer() const noexcept {
        return outer_;
    }

    uint32 OuterNode() const noexcept {
        return outerNode_;
    }

    // 다음 갱신을 시작할 때 이 단위를 대신할 단위의 연결이다. 없으면 nullptr이다. 계약: 지금 도는
    // 단위다.
    const AnimationGraphBinding* NextBinding() const noexcept {
        const AnimationGraphUnit* const next =
            outer_ != nullptr ? outer_->CallOf(outerNode_).next.Get() : nullptr;
        return next != nullptr ? &next->Binding() : nullptr;
    }

    // InputPoses의 input에 자세를 주는 바깥 노드의 번호다. 주 그래프에는 없다.
    uint32 OuterInput(uint32 input) const noexcept {
        return outerInputs_[input];
    }

    // 상태 기계의 경로다. 주 그래프면 상태 기계의 이름 그대로다.
    Name MachinePath(uint32 machine) const noexcept {
        return machinePaths_[machine];
    }

    // 이 그래프와 안쪽 그래프에서 컴포넌트까지 가는 관성 요청이 나올 수 있는지다.
    bool UsesComponentInertia() const noexcept;

    // 한 갱신에 이 단위의 노드가 적을 재생의 수다. 입력이 있는 노드가 재생까지 하면 더 많을 수
    // 있다.
    usize CountPlaybacks() const noexcept;

    // 부르는 노드의 핀이 갱신마다 정하는 파라미터인지다.
    bool IsParameterGiven(uint32 parameter) const noexcept {
        return outerParameters_.Contains(parameter);
    }

    // 성공한 갱신을 아직 지나지 않은 단위인지다. 레이어로 끼운 단위는 끼운 때부터 센다.
    bool IsFirstUpdate() const noexcept;

    // --- 레이어 ---

    // 기다리는 것을 모두 끼운 뒤에 있을 단위를 바깥부터 준다. 이 단위도 든다.
    template <typename Fn>
    void ForEachPlanned(Fn&& fn) noexcept {
        VisitPlanned(*this, fn);
    }

    template <typename Fn>
    void ForEachPlanned(Fn&& fn) const noexcept {
        VisitPlanned(*this, fn);
    }

    // 끼우기를 기다리는 단위만 준다.
    template <typename Fn>
    void ForEachWaiting(Fn&& fn) noexcept {
        for (Call& call : calls_) {
            if (call.next) {
                call.next->ForEachPlanned(fn);
            } else {
                call.unit->ForEachWaiting(fn);
            }
        }
    }

    // ForEachPlanned가 주는 단위의 합이다.
    AnimationUnitTotals PlannedTotals() const noexcept;

    // 이름이 name인 Layer 노드의 번호다(Calls). 없으면 비어 있다.
    Optional<uint32> FindLayer(Name name) const noexcept;
    // Layer 노드 index가 부르는 그래프를 바꾼다. layer가 비어 있으면 노드의 기본 그래프다.
    // AnimationGraphInstance::SetLayer가 부른다.
    Result<AnimationLayerResult> SetLayer(uint32 index,
                                          SharedPtr<const AnimationGraphBinding> layer) noexcept;
    // 기다리던 단위를 모두 끼운다. 끼운 것이 있으면 참이다. 실패하지 않는다. 그 뒤에 인스턴스가
    // 단위의 목록을 다시 만든다.
    bool PlaceWaiting() noexcept;
    // 갱신이 성공했다. 바꾼 레이어를 잇는 일이 끝났다.
    void EndContinuedLayers() noexcept;

    // --- 갱신 ---

    // 결과 노드부터 차례가 온 노드를 모두 갱신한다. source의 가중과 비율, 선택을 결과 노드가 그대로
    // 받는다. 부르는 노드의 기록이거나, 주 그래프면 전체를 차지하는 기록이다. 오류: 할당 실패.
    Result<void> Update(const AnimationPoseRecord& source) noexcept;
    // source의 가중에 비율을 곱해 node를 갱신하게 한다. source는 다른 단위의 기록이어도 된다.
    void RequestPose(const AnimationPoseRecord& source, uint32 node, float weight,
                     const AnimationPoseUpdate& options) noexcept;
    // 앞 갱신에 돌지 않아 다시 시작하는 노드인지다.
    bool IsRestarted(uint32 node) const noexcept;
    // from에서 출력 쪽으로 올라가며 받을 노드에 요청을 준다. 이 그래프의 출력에 닿으면 바깥
    // 그래프에서 이어 올라간다. 오류: 할당 실패.
    Result<void> RequestInertialBlend(uint32 from,
                                      const AnimationInertialRequest& request) noexcept;
    // 이번 갱신의 안쪽 재생 가운데 누적 가중이 가장 큰 것의 남은 시간을 바깥의 부르는 노드에
    // 적는다. 진행이 끝난 뒤 안쪽 단위부터 부른다. 주 그래프면 아무것도 하지 않는다.
    void PassRemainingTime() noexcept;

    // --- 상태 기계 ---

    // 경로가 같은 상태 기계의 번호다. 없으면 비어 있다.
    Optional<uint32> FindMachinePath(Name path) const noexcept;
    // state가 비어 있으면 지금 상태다. machine이 비어 있으면 condition 번호의 상태 기계다. 없으면
    // 비어 있다.
    Optional<AnimationFoundState> FindState(Name machine, Name state,
                                            uint32 condition) const noexcept;
    // 상태 기계에서 진행 중인 그 전이 가운데 가장 새것이다. 없으면 nullptr이다.
    const AnimationActiveTransition* FindActiveTransition(uint32 machine,
                                                          uint32 transition) const noexcept;
    // 앞 갱신이 끝났을 때의 남은 시간이다. enteredUpdate는 상태에 들어간 갱신의 번호다.
    AnimationRemainingTime RemainingTime(const AnimationMachineState& state,
                                         uint64 enteredUpdate) const noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 번호가 update인 갱신에 machine이 state로 들어가게 한다.
    void ForceState(uint32 machine, uint32 state, uint64 update) noexcept;
#endif
    // 이 단위의 모든 상태 기계에 요청을 더하고 뺀다. 인자는 부르는 쪽이 검사했다.
    void AddTransitionRequest(Name name, const AnimationTransitionRequestOptions& options,
                              double worldSeconds) noexcept;
    void RemoveTransitionRequests(Name name) noexcept;

    // 조건을 계산하는 동안 전이 요청을 찾을 곳이다. 없으면 nullptr이다.
    AnimationTransitionRequests* AskedRequests() const noexcept {
        return askedRequests_;
    }

    void SetAskedRequests(AnimationTransitionRequests* requests) noexcept {
        askedRequests_ = requests;
    }

    // --- 평가 ---

    // 이번 갱신에 차례가 왔고 자세를 평가하는 노드인지다.
    bool IsEvaluated(uint32 node) const noexcept;
    // 평가할 노드를 모두 평가한다. 결과는 Record(0).output이다. 오류: 할당 실패.
    Result<void> EvaluateNodes(const RequiredBones& required,
                               const AnimationGraphEvaluation& options) noexcept;
    Result<void> EvaluateNode(uint32 node, const RequiredBones& required,
                              const AnimationGraphEvaluation& options) noexcept;
    // Record(node).output에 막 낸 자세를 편집기가 부탁했으면 남긴다(28.2절). 읽는 노드가 버퍼를
    // 이어받아 고치기 전에 부른다.
    void CapturePose(uint32 node, const RequiredBones& required) noexcept;

private:
    // 부르는 노드 하나의 안쪽이다.
    struct Call {
        UniquePtr<AnimationGraphUnit> unit;
        // 다음 갱신을 시작할 때 unit을 대신할 단위다. 없을 수 있다.
        UniquePtr<AnimationGraphUnit> next;
        // 지금까지 바꾼 횟수다. 시드에 쓴다.
        uint32 changes = 0;
        // 보이던 unit을 바꿨고 그 뒤로 성공한 갱신이 없다. 노드의 차례가 오면 관성을 부탁하고,
        // unit이 처음 상태에 들어가며 바깥의 입력을 되돌리지 않게 한다. 노드가 되돌려지면 거짓이다.
        bool continues = false;
    };

    template <typename Unit, typename Fn>
    static void VisitPlanned(Unit& unit, Fn& fn) noexcept {
        fn(unit);
        for (const Call& call : unit.calls_) {
            Unit& called = call.next ? *call.next : *call.unit;
            VisitPlanned(called, fn);
        }
    }

    Call& CallOf(uint32 node) noexcept {
        return calls_[Program().Poses()[node].boundary];
    }

    const Call& CallOf(uint32 node) const noexcept {
        return calls_[Program().Poses()[node].boundary];
    }

    // 이 단위나 바깥의 단위가 끼우기를 기다리는지다.
    bool IsWaiting() const noexcept;
    // 노드 index가 layer를 부를 수 있는지다. 그래프의 수는 보지 않는다. 오류: 할당 실패.
    Result<AnimationLayerResult> CheckLayer(uint32 index,
                                            const AnimationGraphBinding& layer) const noexcept;
    // 끼우기를 기다리는 call.next를 버리고 도는 것을 남긴다. 오류: 할당 실패.
    Result<AnimationLayerResult> CancelLayer(Call& call) noexcept;
    // 안쪽에서 기다리는 것을 모두 버린다.
    void DropWaiting() noexcept;
    // 사라지기 전에, 되돌리라는 부탁 가운데 아직 입력까지 가지 않은 것을 바깥 입력에 넘긴다.
    void HandOverResets() noexcept;
    // node를 되돌렸다. 그 입력에 되돌리라는 부탁을 넘긴다.
    void PassReset(uint32 node) noexcept;
    // 부르는 노드 node의 레이어를 막 바꿨으면 그 앞의 자세와 잇는다. 오류: 할당 실패.
    Result<void> BlendLayer(uint32 node) noexcept;

    void* State(const AnimationPoseNode& pose) const noexcept {
        return states_.At(pose.stateOffset);
    }

    // 이 단위를 부르는 노드다. 주 그래프의 단위에는 없다.
    void SetCaller(AnimationGraphUnit& outer, uint32 node) noexcept {
        outer_ = &outer;
        outerNode_ = node;
    }

    Result<void> InitializePaths() noexcept;
    // 바깥의 입력과 파라미터를 안쪽의 번호와 맞춘다.
    Result<void> MatchCall(const AnimationCallNode& call) noexcept;
    Result<void> InitializeCalls() noexcept;
    // call이 부를 단위를 만든다. changes는 그 노드의 그래프를 바꾼 횟수다.
    Result<UniquePtr<AnimationGraphUnit>> MakeCalled(const AnimationCallNode& call,
                                                     SharedPtr<const AnimationGraphBinding> graph,
                                                     uint32 changes) noexcept;

    // 남은 시간을 견줄 때 쓰는 가중이다. 부르는 노드면 자기의 가중이 아니라 안쪽 재생의 것이다.
    float PlayerWeight(uint32 node) const noexcept {
        const AnimationPoseRecord& record = records_[node];
        return Program().Poses()[node].kind == AnimationNodeKind::CallGraph ? record.remainingWeight
                                                                            : record.weight;
    }

    AnimationGraphUnit& Called(const AnimationPoseNode& pose) const noexcept {
        return *calls_[pose.boundary].unit;
    }

    Result<void> UpdateNode(uint32 node) noexcept;
    // 부르는 노드의 핀 값을 안쪽 파라미터에 넣고 안쪽을 갱신한다.
    Result<void> UpdateCall(uint32 node) noexcept;
    // from에 이미 요청의 표시가 있다. 이 단위의 출력까지 닿았는지는 결과 노드의 표시로 안다.
    Result<void> RaiseInertialRequest(uint32 from,
                                      const AnimationInertialRequest& request) noexcept;
    // 요청이 닿은 입력에서 이어 부르는 노드의 안쪽을 지나간다. 안쪽의 출력에 닿았으면 참이다.
    Result<bool> RaiseThroughCall(uint32 node, const AnimationInertialRequest& request) noexcept;
    // EvaluateNode의 본문이다.
    Result<void> ProduceNode(uint32 node, const RequiredBones& required,
                             const AnimationGraphEvaluation& options) noexcept;
    Result<void> EvaluateInputPose(const AnimationPoseNode& pose, AnimationPoseRecord& record,
                                   const RequiredBones& required,
                                   const AnimationGraphEvaluation& options) noexcept;
    // node가 받았지만 가져가지 않은 입력의 버퍼를 놓는다.
    void ReleaseInputs(const AnimationPoseNode& pose) noexcept;
    void ResetNode(uint32 node) noexcept;
    // 상태 기계마다의 전이 요청을 만든 때로 되돌린다.
    void ResetTransitionRequests() noexcept;
    // 이름이 비어 있으면 condition 번호의 상태 기계다. 없으면 nullptr이다.
    const AnimationMachineNode* FindMachine(Name name, uint32 condition) const noexcept;
    animation_nodes::StateMachineNode&
    MachineState(const AnimationMachineNode& machine) const noexcept;
    void CountReaders() noexcept;

    Allocator& allocator_;
    AnimationGraphInstance& instance_;
    SharedPtr<const AnimationGraphBinding> binding_;
    AnimationNodeMemory states_;
    uint64 randomSeed_ = 0;
    // 상태를 만든 노드의 수다. 이 앞의 것만 지운다.
    uint32 createdNodes_ = 0;
    AnimationValueEvaluator values_;
    Array<AnimationPoseRecord> records_;
    // 상태 기계가 조건을 계산하는 동안만 그 상태 기계의 요청을 가리킨다.
    AnimationTransitionRequests* askedRequests_ = nullptr;

    // --- 그래프 부르기 ---
    // 이 단위를 부르는 노드가 있는 단위와 그 노드다. 주 그래프면 nullptr이다.
    AnimationGraphUnit* outer_ = nullptr;
    uint32 outerNode_ = 0;
    // InputPoses마다 자세를 주는 바깥 노드의 번호다.
    Array<uint32> outerInputs_;
    // 부르는 노드의 값 입력마다 이 그래프의 파라미터 번호다.
    Array<uint32> outerParameters_;
    // 부르는 노드의 이름을 이은 경로다. 주 그래프면 비어 있거나 인스턴스의 경로다.
    Name path_;
    // Machines와 순서가 같다.
    Array<Name> machinePaths_;
    // Calls와 순서가 같다.
    Array<Call> calls_;
    // 처음 갱신하는 번호다. 레이어를 끼울 때 적는다.
    uint64 firstUpdate_ = 0;
};

} // namespace rocks
