#pragma once

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/AnimationGraphSlotShare.h>
#include <AnimationGraph/AnimationGraphStep.h>
#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationLayerResult.h>
#include <AnimationGraph/AnimationParameterState.h>
#include <AnimationGraph/AnimationPlaybackRecord.h>
#include <AnimationGraph/AnimationPoseBufferPool.h>
#include <AnimationGraph/AnimationDebugVisitor.h>
#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationGraph/AnimationStateWarning.h>
#include <AnimationGraph/AnimationSyncPoint.h>
#include <AnimationGraph/AnimationSyncWarning.h>
#include <AnimationGraph/AnimationValueRef.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraph/Trace/AnimationPoseCaptureKey.h>
#include <AnimationRuntime/Blend/AnimationBlendEventHit.h>
#include <AnimationRuntime/ClipEventFilterContext.h>
#include <AnimationRuntime/ClipEventHit.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlender.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseChannels.h>
#include <AnimationRuntime/QueuedClipEvent.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

class AnimationGraphUnit;
class AnimationPoseCaptures;
class AnimationStateMachineContext;
class AnimationSyncGroups;
class AnimationTransitionStack;
struct AnimationCapturedPose;
struct AnimationFoundState;
struct AnimationGraphTrace;
struct AnimationNodeType;
struct AnimationPoseRecord;
struct AnimationTransitionRequestOptions;
struct AnimationUnitTotals;

#if ROCKS_WITH_EDITOR_DATA
// DebugCapturePoses의 부탁 한 번이 살아 있는 평가의 수다.
inline constexpr uint32 AnimationPoseCaptureEvaluations = 60;
#endif

// 캐릭터 하나가 재생하는 그래프다(Docs/Design/AnimationGraph 14.4절). 갱신에서 시간을 옮기고
// 이벤트와 root motion을 모으고, 평가에서 자세와 커브와 속성을 만든다. 갱신만 하고 평가를
// 건너뛰어도 된다.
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
//   if (auto evaluated = instance.Evaluate(required, pose, channels); !evaluated) { ... }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 번에 한 스레드만 쓴다. 만들고 지우는 것은
// 게임 스레드에서 한다.
class ROCKS_ANIMATIONGRAPH_API AnimationGraphInstance {
public:
    explicit AnimationGraphInstance(Allocator& allocator) noexcept;

    AnimationGraphInstance(const AnimationGraphInstance&) = delete;
    AnimationGraphInstance& operator=(const AnimationGraphInstance&) = delete;
    ~AnimationGraphInstance() noexcept;

    // binding의 노드와, 부르는 그래프의 노드마다 상태를 만든다. 다른 함수보다 먼저 한 번만 부른다.
    // 오류: 부르는 그래프가 AnimationMaxGraphUnits보다 많음 CapacityExceeded, 노드의 create가 낸
    // 오류(할당 실패). 실패하면 이 객체를 버린다.
    //
    // randomSeed는 무작위 재생의 시드다. 같은 시드로 같은 갱신을 하면 결과가 같다. 이벤트의 확률은
    // AnimationGraphEventStep의 난수를 쓴다.
    //
    // path는 이 인스턴스가 받고 내는 모든 경로의 앞이다. 후처리 그래프는 PostProcess를
    // 준다(19.9절). 그때 "PostProcess/Upper/Recoil"로 묻고, 상태가 바뀐 기록의 이름도 그렇게
    // 나온다.
    Result<void> Initialize(SharedPtr<const AnimationGraphBinding> binding, uint64 randomSeed = 0,
                            Name path = {}) noexcept;

    // 다음 갱신부터 쓸 주 그래프의 파라미터 전체다(AnimationValueEvaluator::SetParameters).
    Result<void> SetParameters(Span<const AnimationValueSlot> values) noexcept;

    // 다음 갱신부터 쓸 파라미터 하나다. path는 부르는 노드의 이름을 앞에 붙인 경로다(19.8절):
    // "Upper/Recoil". 주 그래프의 것은 이름 그대로이고, SetParameters가 덮는다.
    //
    // 오류: 그런 파라미터가 없음 NotFound, 타입이 다름 TypeMismatch, 부르는 노드의 핀이 정함
    // Unsupported. 끼우기를 기다리는 레이어가 있으면 끼운 뒤의 모습으로 판정한다. 계약: 실수는
    // 유한하다.
    Result<void> SetParameter(Name path, AnimationValueType type,
                              AnimationValueSlot value) noexcept;
    // 다음 갱신부터 파라미터 하나를 그래프가 선언한 기본값으로 되돌린다. 오류는 SetParameter와
    // 같다.
    Result<void> ResetParameter(Name path, AnimationValueType type) noexcept;
    // 지금 도는 그래프의 파라미터다. 오류: 없음 NotFound, 타입이 다름 TypeMismatch.
    Result<AnimationParameterState> Parameter(Name path, AnimationValueType type) const noexcept;

    // 경로가 path인 Layer 노드의 그래프를 바꾼다(19.8절). layer는 이 인스턴스와 같은 메시로
    // 연결한 것이고, 비어 있으면 노드의 기본 그래프다.
    //
    // 다음 갱신을 시작할 때 바뀐다. 그때까지는 옛 레이어가 보인다. 한 번도 갱신하지 않았거나
    // Reset한 뒤면 바로 바뀐다. 지금 도는 것과 같은 자료를 넣으면 다시 시작하지 않고, 기다리던
    // 다른 것만 취소한다.
    //
    // 사용 예:
    //   auto layer = BindAnimationGraph(rifle, mesh, allocator);
    //   if (!layer) { return Result<void>::Failure(layer.Error()); }
    //   auto set = instance.SetLayer(names.Upper, layer.Value());
    //   if (!set) { return Result<void>::Failure(set.Error()); }
    //   if (!set.Value().IsAccepted()) { ... }   // status와 name이 까닭이다
    //
    // 오류: 할당 실패. 그때와 거부한 때는 아무것도 바뀌지 않는다. 계약(ROCKS_ASSERT): layer의 본이
    // 이 인스턴스의 연결과 같은 객체다. 스레드: 게임 스레드. Update와 Evaluate 사이에 불러도 된다.
    Result<AnimationLayerResult> SetLayer(Name path,
                                          SharedPtr<const AnimationGraphBinding> layer) noexcept;

    // 경로가 path인 Layer 노드가 있는지다. SetLayer와 같은 곳을 찾으므로 끼우기를 기다리는 레이어
    // 안의 것도 있다. 그래프를 연결하기 전에 넣을 곳이 있는지 볼 때 쓴다. 오류: NamePool의 오류.
    Result<bool> HasLayer(Name path) const noexcept;

    // 지금 도는 그래프 가운데 경로가 path인 것이다. 빈 이름이면 주 그래프다. 없으면 nullptr이다.
    // 다음 갱신, SetLayer, Reset까지 유효하다.
    const AnimationGraphBinding* FindGraph(Name path) const noexcept;

    // 바꿔서 물러난 레이어의 연결이다. Events의 source와, 구간이 끝나지 않은 이벤트의 클립을 쥔다.
    // 받는 쪽이 그 구간의 끝을 낸 뒤 ReleaseRetiredLayers로 놓는다. 놓지 않으면 쌓인다.
    Span<const SharedPtr<const AnimationGraphBinding>> RetiredLayers() const noexcept {
        return retiredLayers_.View();
    }

    void ReleaseRetiredLayers() noexcept;

    // 그래프를 갱신하고 재생을 진행한다. 오류: 할당 실패. 그때는 일부만 진행했을 수 있고, 다음
    // 갱신이 성공할 때까지 평가가 실패한다.
    Result<void> Update(const AnimationGraphStep& step) noexcept;

    // 마지막 갱신의 자세와 커브와 속성을 쓴다. 갱신한 적이 없으면 참조 pose이고 channels는 비어
    // 있다. pose는 required의 평가 목록 칸만 쓴다.
    //
    // options.isQuery면 관성을 뺀 자세를 주고, 다음 갱신과 평가의 결과를 바꾸지 않는다.
    //
    // 오류: 마지막 갱신이 실패했음 NotReady, 할당 실패. 실패하면 pose와 channels는 그대로다.
    // 계약(ROCKS_ASSERT): pose는 연결의 본으로 맞춰 두었다(Pose::Reset).
    Result<void> Evaluate(const RequiredBones& required, Pose& pose, PoseChannels& channels,
                          const AnimationGraphEvaluation& options = {}) noexcept;

    // 처음 상태로 되돌린다. 파라미터와 바꾼 레이어는 그대로다. 기다리던 레이어는 끼운다. 할당하지
    // 않는다.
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

    // InertialRequests에 요청이 나올 수 있는지다. 컴포지션의 요청은 세지 않는다. 컴포넌트는 이것이
    // 참이면 그래프를 시작할 때부터 지난 pose를 기억한다.
    bool UsesComponentInertia() const noexcept;

    // 평가할 때 컴포넌트가 준 값(AnimationGraphEvaluation::inputs)을 읽는 노드가 있는지다. 부르는
    // 그래프와 지금 끼운 레이어도 본다.
    bool UsesInputs() const noexcept;

    // 본 몇 개의 자세만 물어도 모든 본을 계산해야 하는 노드(AnimationNodeType::needsEveryBone)가
    // 있는지다. 보는 범위는 UsesInputs와 같다.
    bool NeedsEveryBone() const noexcept;

    // 커브에 따라 자세를 바꾸는 노드(AnimationNodeType::readsCurves)가 있는지다. 보는 범위는
    // UsesInputs와 같다.
    bool ReadsCurves() const noexcept;

    // 이 그래프나 부르는 그래프에 slot의 컴포지션을 보이는 노드가 있는지다.
    bool ShowsSlot(Name slot) const noexcept;

    // 컴포지션이 부탁한 관성이 그래프의 관성 노드에 남아 있는지다. 참이면 보이지 않는 캐릭터도
    // 계속 갱신하고 평가한다.
    bool HasCompositionInertia() const noexcept {
        return hasCompositionInertia_;
    }

    // 아래의 machine은 상태 기계의 이름이다. 부르는 그래프 안의 것은 부르는 노드의 이름을 앞에
    // 붙인 경로다(19.2절): "Upper/Locomotion".
    //
    // 상태 기계의 지금 상태다. 아직 갱신하지 않았거나 분기점에 머물면 빈 이름이다. 없는 상태 기계면
    // 비어 있다.
    Optional<Name> CurrentState(Name machine) const noexcept;

    // 마지막 갱신에서 상태가 상태 기계 안에서 차지한 비율이다. 없는 상태 기계나 상태면 비어 있다.
    Optional<float> StateWeight(Name machine, Name state) const noexcept;

    // 지금 상태에 머문 시간(초)이다. 없는 상태 기계면 비어 있다.
    Optional<double> StateSeconds(Name machine) const noexcept;

    // 부르는 그래프의 것까지 모든 상태 기계에 전이를 부탁한다(17.2절). 조건의 TransitionRequested
    // 노드가 읽는다. worldSeconds는 AnimationGraphStep::worldSeconds와 같은 시계의 지금 시각이다.
    // 오류: 빈 이름, 0 이하이거나 유한하지 않은 lifetime은 InvalidArgument. 그때 아무 데도 넣지
    // 않는다.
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
    bool TakeInvalidValue() noexcept;

    // 도는 그래프와 마지막 갱신에 돈 노드, 재생, 상태 기계를 out에 모은다(20.3절). 진단과 편집기가
    // 쓴다. 인스턴스를 바꾸지 않는다. 갱신한 적이 없거나 마지막 갱신이 실패했으면 그래프만 모은다.
    // 오류: 할당 실패. 그때 out은 비어 있다. 사용 예: AnimationGraphTrace.h.
    Result<void> CollectTrace(AnimationGraphTrace& out) const noexcept;

    // 마지막 갱신에 value가 가졌던 값이다(21.7.2절). 파라미터는 그 뒤에 넣은 값도 바로 보인다.
    // graph는 AnimationGraphTrace::graphs의 번호다. 값을 새로 계산하지 않는다. 파라미터가 아니면 그
    // 갱신에 계산했을 때만 있다. 갱신한 적이 없거나, 마지막 갱신이 실패했거나, 그런 자리가 없으면
    // 비어 있다. value는 도는 프로그램의 것이어야 뜻이 있다(AnimationGraphData::programHash).
    Optional<AnimationValueSlot> TracedValue(uint32 graph, AnimationValueRef value) const noexcept;

    // 마지막 갱신에 돈 노드 가운데 상태를 View로 보이는 것마다 visitor(view)를 부른다(22.6절). 다른
    // 모듈의 노드가 디버그 표시나 편집기에 자기 상태를 보이는 길이다. 불린 그래프와 지금 끼운
    // 레이어도 본다. 갱신한 적이 없거나 마지막 갱신이 실패했으면 부르지 않는다. view는 부르는
    // 동안만 유효하고, 그동안 그래프를 갱신하거나 평가하지 않는다.
    //
    //   instance.ForEachDebugView<PoseRetargetDebugView>(
    //       [&](const PoseRetargetDebugView& view) noexcept { Draw(view); });
    template <typename View, typename Visitor>
    void ForEachDebugView(Visitor&& visitor) const noexcept {
        VisitDebugViews(AnimationDebugVisitor::Of<View>(visitor));
    }

    // 위와 같다. 이 타입을 감춘 클래스가 자기 ForEachDebugView를 만들 때 쓴다.
    void VisitDebugViews(const AnimationDebugVisitor& visitor) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 편집기가 도는 그래프를 바꾸는 함수다(21.7.4절). 다음 갱신에만 듣는다. 그 갱신에 상태 기계나
    // 노드가 돌지 않거나, 그 전에 Reset하거나 레이어가 바뀌면 버린다.

    // 상태 기계가 섞지 않고 state로 들어간다. 도는 전이는 버리고, 그 갱신에는 조건을 보지 않는다.
    // 알림은 보통 전이와 같이 낸다. machine은 CurrentState의 것과 같은 경로다. 오류: 그런 상태
    // 기계나 상태가 없음(분기점도 같다) NotFound, 마지막 갱신에 돌지 않았거나 실패했음 NotReady.
    Result<void> DebugSetState(Name machine, Name state) noexcept;

    // 스스로 시간이 가는 클립 재생을 seconds로 옮긴다. 거기서부터 그 갱신의 시간만큼 간다. 건너뛴
    // 구간의 이벤트는 내지 않는다. 동기 그룹에 있으면 그 갱신을 이끌어 나머지가 따른다. 한 노드에
    // 재생이 여럿이면 몫이 가장 큰 것을 옮긴다. 범위를 넘은 시간은 끝으로 자른다. 상태 기계의 자동
    // 전이는 그 갱신까지 옛 자리의 남은 시간으로 정하고, 다음 갱신부터 새 자리를 본다.
    //
    // graph는 그래프의 경로다. program은 그 그래프의 AnimationGraphData::programHash이고 node는 그
    // 프로그램의 pose 노드 번호다.
    //
    // 오류: 유한하지 않은 시간 InvalidArgument, 그런 그래프나 클립 재생이 없음 NotFound, 마지막
    // 갱신에 돌지 않았거나 실패했음과 다른 프로그램이 돎 NotReady, 컴포지션이 이끄는 동기 그룹에
    // 있음 Unsupported.
    Result<void> DebugSetPlaybackPosition(Name graph, const ContentHash& program, uint32 node,
                                          double seconds) noexcept;

    // keys의 노드가 내는 자세와 커브를 평가마다 남긴다(28.2절). 부탁은 평가
    // AnimationPoseCaptureEvaluations번 뒤에 저절로 끝나고, 같은 열쇠로 다시 부르면 늘어난다. 보는
    // 동안 프레임마다 부르고 그만 볼 때는 부르지 않으면 된다. 여러 곳이 부탁하면 합쳐진다.
    // options.isQuery인 평가는 남기지 않고 수도 줄이지 않는다. 부탁이 없으면 평가에 드는 일이 없다.
    //
    // 새 열쇠가 있었으면 참이다. 그 자세는 다음 평가 뒤에 있다. 이 그래프에 없는 열쇠도 받는다(돌지
    // 않는 노드와 같다). 오류: 할당 실패.
    //
    // 사용 예:
    //   (void)instance.DebugCapturePoses(keys);
    //   ...다음 평가 뒤...
    //   const AnimationCapturedPose* const pose = instance.DebugCapturedPose(keys[0]);
    //   if (pose != nullptr && pose->state == AnimationPoseCaptureState::Captured) { ... }
    Result<bool> DebugCapturePoses(Span<const AnimationPoseCaptureKey> keys) noexcept;

    // 부탁한 것의 지금이다. 부탁한 적이 없거나 끝났으면 nullptr이다. 다음에 평가하거나 부탁할
    // 때까지 유효하다.
    const AnimationCapturedPose*
    DebugCapturedPose(const AnimationPoseCaptureKey& key) const noexcept;
#endif

    // 평가에 쓰는 버퍼다. 진단과 시험이 수를 본다.
    const AnimationPoseBufferPool& Buffers() const noexcept {
        return buffers_;
    }

private:
    // 부르는 그래프와 지금 끼운 레이어까지, flag가 참인 노드가 있는지다.
    bool HasNodeWith(bool AnimationNodeType::* flag) const noexcept;

    friend class AnimationEvaluateContext;
    friend class AnimationGraphUnit;
    friend class AnimationStateMachineContext;
    friend class AnimationTransitionStack;
    friend class AnimationUpdateContext;

    // 평가할 것이 있는지다.
    enum class Status : uint8 {
        NeverUpdated,
        Ready,
        UpdateFailed
    };

    // 파라미터 하나가 있는 실행 단위와 그 안의 번호다.
    struct ParameterPlace {
        AnimationGraphUnit* unit = nullptr;
        uint32 index = 0;
    };

    // --- 레이어 ---
    // 지금 도는 단위 가운데 경로가 path인 것이다. 없으면 nullptr이다.
    AnimationGraphUnit* FindUnit(Name path) const noexcept;
    // 기다리는 레이어를 모두 끼운 뒤의 단위에서 찾는다.
    AnimationGraphUnit* FindPlannedUnit(Name path) const noexcept;
    // unit이 nullptr이면 NotFound다.
    Result<ParameterPlace> FindParameter(AnimationGraphUnit* unit, Name name,
                                         AnimationValueType type) const noexcept;
    // value가 nullptr이면 기본값이다. 오류는 SetParameter와 같다.
    Result<void> WriteParameter(Name path, AnimationValueType type,
                                const AnimationValueSlot* value) noexcept;
    // 단위가 totals만큼 있어도 끼우기와 갱신이 할당하지 않게 한다. 오류: 할당 실패.
    Result<void> ReserveUnits(const AnimationUnitTotals& totals) noexcept;
    // units_를 다시 만든다.
    void ListUnits() noexcept;
    // 기다리던 레이어를 끼운다.
    void PlaceLayers() noexcept;
    // 사라질 단위의 연결을 retiredLayers_에 옮긴다.
    void RetireUnits(const AnimationGraphUnit& unit) noexcept;
    void EndContinuedLayers() noexcept;

    // 경로가 machine인 상태 기계의 상태다. state가 비어 있으면 지금 상태다.
    Optional<AnimationFoundState> FindState(Name machine, Name state) const noexcept;
    Result<void> AddInertialRequest(const AnimationInertialRequest& request) noexcept;

    // --- 진행 ---
    Result<void> Advance() noexcept;
    // 노드에서 한 재생이 차지하는 이벤트의 가중과 root motion의 비율이다.
    struct PlaybackShare {
        float weight = 0.0f;
        float rootMotion = 0.0f;
        bool inactive = false;
    };

    // 시간을 옮긴 재생에서 남은 시간, root motion, 이벤트를 뽑는다. binding은 재생이 있는 실행
    // 단위의 것이다.
    Result<void> CollectClip(const AnimationGraphBinding& binding,
                             const AnimationClipPlayback& playback,
                             AnimationPoseRecord& record) noexcept;
    Result<void> CollectBlend(const AnimationGraphBinding& binding,
                              const AnimationBlendPlayback& playback,
                              AnimationPoseRecord& record) noexcept;
    ClipEventFilterContext EventFilter(const PlaybackShare& share) const noexcept;
    bool ExtractsRootMotion(const PlaybackShare& share) const noexcept;

    // --- 진단 ---
    Result<void> FillTrace(AnimationGraphTrace& out) const noexcept;
    // out에 이미 있는 그래프 가운데 unit의 번호다.
    uint32 FindTracedGraph(const AnimationGraphTrace& out,
                           const AnimationGraphUnit& unit) const noexcept;
    // out의 마지막 그래프인 unit의 것을 더한다.
    Result<void> TraceNodes(const AnimationGraphUnit& unit,
                            AnimationGraphTrace& out) const noexcept;
    Result<void> TraceMachines(const AnimationGraphUnit& unit,
                               AnimationGraphTrace& out) const noexcept;
    Result<void> TracePlaybacks(AnimationGraphTrace& out) const noexcept;
    // out의 마지막 상태 기계인 found의 전이를 더한다.
    Result<void> TraceTransitions(const AnimationFoundState& found,
                                  AnimationGraphTrace& out) const noexcept;

    // --- 평가 ---
    // Evaluate의 본문이다. 밖에서 남길 자세의 시작과 끝을 알린다.
    Result<void> EvaluateGraph(const RequiredBones& required, Pose& pose, PoseChannels& channels,
                               const AnimationGraphEvaluation& options) noexcept;
    Result<void> SizeWorkPose(Array<Transform3f>& pose) noexcept;

    Allocator& allocator_;
    // unit_과 그 안쪽 단위 모두다. 바깥의 것이 앞에 있다.
    Array<AnimationGraphUnit*> units_;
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
    PoseChannels baseChannels_;
    AnimationAttributeBlender attributeBlender_;

    // 물러난 단위의 연결이다. 같은 것은 한 번만 있다.
    Array<SharedPtr<const AnimationGraphBinding>> retiredLayers_;
    // 끼우기를 기다리는 단위가 있을 수 있다.
    bool hasWaitingLayers_ = false;
    // 바꾼 뒤로 성공한 갱신이 없는 레이어가 있을 수 있다(AnimationGraphUnit::EndContinuedLayers).
    bool hasContinuedLayers_ = false;

#if ROCKS_WITH_EDITOR_DATA
    // 남길 자세를 부탁받았을 때만 있다.
    UniquePtr<AnimationPoseCaptures> captures_;
#endif

    // 그래프의 실행 상태다. Initialize가 만든다. 위의 것을 쓰므로 먼저 지운다.
    UniquePtr<AnimationGraphUnit> unit_;
};

} // namespace rocks
