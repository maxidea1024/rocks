#pragma once

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationGraphStep.h>
#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/QueuedClipEvent.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>

namespace rocks {

class CurveSet;
class RequiredBones;
struct SkinnedMeshShared;

// SkeletalMeshComponent 하나가 애니메이션 그래프를 재생하는 상태다(Docs/Design/AnimationGraph
// 15.5절). 자료, 메시와의 연결, 인스턴스, 게임이 준 파라미터 값, 아직 내지 않은 이벤트와 상태가
// 바뀐 기록을 갖는다. 컴포넌트가 그래프를 처음 쓸 때 만들고 컴포넌트와 함께 없앤다. 이벤트 처리기가
// 그래프를 바꾸는 동안에도 이 객체는 남는다.
//
// 사용 예:
//   playback.SetData(graph, shared);
//   if (auto started = playback.Start(mesh, initialValues); !started) { ... }
//   if (auto updated = playback.Update(step); !updated) { ... }            // 프레임마다
//   if (auto kept = playback.KeepEvents(); !kept) { ... }
//   if (auto evaluated = playback.Evaluate(required, options, local, curves); !evaluated) { ... }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: World의 게임 스레드에서만 쓴다.
class SkeletalMeshGraphPlayback {
public:
    explicit SkeletalMeshGraphPlayback(Allocator& allocator) noexcept;

    // --- 자료 ---

    // 로드한 자료를 넣는다. 계약(ROCKS_ASSERT): 재생 중이 아니다.
    void SetData(AssetId asset, SharedPtr<const AnimationGraphShared> data) noexcept;
    // 재생을 멈추고 자료를 놓는다. 게임이 준 값은 남는다.
    void Release() noexcept;

    // 로드한 자료다. 없으면 비어 있다.
    const SharedPtr<const AnimationGraphShared>& Data() const noexcept {
        return data_;
    }

    // 자료를 읽은 그래프 에셋이다.
    AssetId Asset() const noexcept {
        return asset_;
    }

    // --- 파라미터 ---

    // 게임이 준 값을 적는다. 자료가 있으면 이름과 타입을 확인한다. 다음 갱신부터 쓴다. 오류: 없는
    // 이름 NotFound, 다른 타입 TypeMismatch, 할당 실패. 실패하면 앞의 값이 그대로다.
    Result<void> SetParameter(const AnimationGraphParameterValue& value) noexcept;
    // 다음 갱신에 쓸 값이다. 게임이 준 값, initial, 선언의 기본값 가운데 앞의 것이다. 자료가 없으면
    // 앞의 둘만 본다. 이름이 없거나 타입이 다르면 비어 있다.
    Optional<AnimationGraphValue>
    FindParameter(Name name, AnimationValueType type,
                  Span<const AnimationGraphParameterValue> initial) const noexcept;
    // 게임이 준 값을 모두 버린다(다른 그래프를 넣었을 때).
    void ForgetParameters() noexcept;
    // 그래프와 맞지 않는 시작 값을 다음 Start가 다시 알린다.
    void OnInitialParametersChanged() noexcept {
        reportsInitialParameters_ = true;
    }

    // --- 전이 요청(17.2절) ---

    // 상태 기계에 전이를 부탁한다. 재생 중이 아니면 적어 두었다가 첫 갱신에 넣는다. 적어 둔 것이
    // 너무 많으면 가장 오래된 것을 버리고 Warning을 낸다. 오류: 할당 실패. 계약(ROCKS_ASSERT):
    // name이 비어 있지 않고 options.IsValid()다.
    Result<void> RequestTransition(Name name, const AnimationTransitionRequestOptions& options,
                                   double worldSeconds) noexcept;
    // 그 이름의 요청을 모두 지운다. 빈 이름이면 전부다. 적어 둔 것도 지운다.
    void ClearTransitionRequests(Name name) noexcept;
    // 적어 둔 요청을 버린다(그래프나 재생 방식을 바꿨을 때).
    void ForgetTransitionRequests() noexcept {
        waitingRequests_.Clear();
    }

    // --- 재생 ---

    // 인스턴스가 있는지다.
    bool IsPlaying() const noexcept {
        return static_cast<bool>(instance_);
    }

    // mesh에서 Start를 부를 수 있는지다. 이미 재생 중이거나, 자료가 없거나, 이 메시에서 실패한
    // 적이 있으면 거짓이다.
    bool CanStart(const SkinnedMeshShared& mesh) const noexcept;
    // mesh와 연결하고 인스턴스를 만들어 파라미터를 넣는다. 게임이 준 값 가운데 그래프와 맞지 않는
    // 것은 Warning을 내고 버린다. 오류: BindAnimationGraph의 오류, 할당 실패. 그때 Fail을 부른다.
    // randomSeed는 무작위 재생의 시드다. 계약(ROCKS_ASSERT): CanStart(*mesh)다.
    Result<void> Start(const SharedPtr<const SkinnedMeshShared>& mesh,
                       Span<const AnimationGraphParameterValue> initial,
                       uint64 randomSeed) noexcept;
    // 시작하지 못했다. 자료나 메시가 바뀔 때까지 CanStart가 거짓이다.
    void Fail(const SkinnedMeshShared& mesh) noexcept;
    // 인스턴스와 아직 내지 않은 이벤트, 상태가 바뀐 기록을 버린다. 자료와 게임이 준 값은 남는다.
    void Stop() noexcept;

    // 계약(ROCKS_ASSERT): 재생 중이다. 아래도 같다.
    AnimationGraphInstance& Instance() noexcept;
    const AnimationGraphInstance& Instance() const noexcept;
    const AnimationGraphBinding& Binding() const noexcept;

    // 파라미터와 적어 둔 전이 요청을 넣고 갱신한다. 오류: AnimationGraphInstance::Update와 같다.
    Result<void> Update(const AnimationGraphStep& step) noexcept;
    // 방금 갱신에서 상태 기계와 동기 그룹이 알린 것을 Warning 로그로 낸다.
    void ReportUpdateWarnings(const SkinnedMeshShared& mesh) const noexcept;

    // --- 이벤트 ---

    // 시작할 때의 갱신에서 나온 이벤트와 상태가 바뀐 기록을 적어 둔다. 다음 KeepEvents가 앞에
    // 붙인다. 오류: 할당 실패. 그때 둘 다 사라진다.
    Result<void> KeepStartEvents() noexcept;
    // 방금 갱신에서 나온 이벤트를 Events에, 상태가 바뀐 기록을 TakeStateChanges에 둔다. 오류:
    // 할당 실패. 그때 둘 다 사라진다.
    Result<void> KeepEvents() noexcept;

    // 낼 이벤트가 있는지다. 이번 갱신에 이벤트가 하나도 없어도 참이다. 진행 중이던 구간 이벤트가
    // 끝난 것을 알려야 하기 때문이다.
    bool HasEvents() const noexcept {
        return hasEvents_;
    }

    Span<const QueuedClipEvent> Events() const noexcept {
        return events_.View();
    }

    // 상태가 바뀐 기록을 일어난 순서로 꺼낸다. 이벤트와 따로 비워진다.
    Array<AnimationStateChange> TakeStateChanges() noexcept;
    // 꺼낸 배열을 다 쓰고 돌려준다. 다음 기록이 그 메모리를 다시 쓴다.
    void ReuseStateChanges(Array<AnimationStateChange>&& used) noexcept;

    // 이벤트와 상태가 바뀐 기록을 버린다. 시작할 때의 것은 남는다.
    void ClearEvents() noexcept {
        events_.Clear();
        hasEvents_ = false;
        changes_.Clear();
    }

    // --- 평가 ---

    // 마지막 갱신의 자세를 local의 required 평가 목록 칸에 쓴다. 오류:
    // AnimationGraphInstance::Evaluate와 같다. 실패하면 local과 curves는 그대로다.
    Result<void> Evaluate(const RequiredBones& required, const AnimationGraphEvaluation& options,
                          Span<Transform3f> local, CurveSet& curves) noexcept;

private:
    struct WaitingRequest {
        Name name;
        AnimationTransitionRequestOptions options;
    };

    Result<void> FindBinding(const SharedPtr<const SkinnedMeshShared>& mesh) noexcept;
    Result<void> FillParameters(const SkinnedMeshShared& mesh,
                                Span<const AnimationGraphParameterValue> initial) noexcept;

    Allocator& allocator_;
    AssetId asset_;
    SharedPtr<const AnimationGraphShared> data_;
    SharedPtr<const AnimationGraphBinding> binding_;
    UniquePtr<AnimationGraphInstance> instance_;
    // 시작하지 못한 메시 사본의 번호다. 0이면 없다.
    uint64 failedMesh_ = 0;

    // 게임이 준 값이다. 이름은 겹치지 않는다.
    Array<AnimationGraphParameterValue> given_;
    // 재생 중이면 프로그램의 파라미터마다의 지금 값이다.
    Array<AnimationValueSlot> values_;
    bool reportsInitialParameters_ = true;
    bool invalidValueReported_ = false;
    // 재생을 기다리는 전이 요청이다. 온 순서다.
    Array<WaitingRequest> waitingRequests_;
    bool droppedRequestReported_ = false;

    Array<QueuedClipEvent> startEvents_;
    Array<QueuedClipEvent> events_;
    bool hasEvents_ = false;
    Array<AnimationStateChange> startChanges_;
    Array<AnimationStateChange> changes_;

    Pose pose_;
};

} // namespace rocks
