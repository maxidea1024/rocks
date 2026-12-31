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
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>
#include <WorldIntegration/Components/AnimationLayerState.h>

#include "SkeletalMeshAnimationLayers.h"
#include "SkeletalMeshAnimationSource.h"
#include "SkeletalMeshLayerClips.h"

namespace rocks {

class PoseChannels;
class RequiredBones;
struct AnimationLayerResult;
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
//   if (auto evaluated = playback.Evaluate(required, options, local, channels); !evaluated) { ... }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: World의 게임 스레드에서만 쓴다.
class SkeletalMeshGraphPlayback {
public:
    explicit SkeletalMeshGraphPlayback(
        Allocator& allocator, SkeletalMeshGraphRole role = SkeletalMeshGraphRole::Main) noexcept;

    // 컴포넌트에서 맡은 일이다. 게임이 주는 이름과 레이어의 경로가 이것에 따라 다르다.
    SkeletalMeshGraphRole Role() const noexcept {
        return role_;
    }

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

    // 이벤트를 내는 동안 쥘 자료다. 처리기가 그래프를 바꿔도 클립이 살아 있다.
    SkeletalMeshAnimationSource Source() const noexcept;

    // 게임이 준 값이나 레이어, 기다리는 전이 요청이 있는지다.
    bool HasRequests() const noexcept {
        return !given_.IsEmpty() || !layers_.All().IsEmpty() || !waitingRequests_.IsEmpty();
    }

    // --- 파라미터 ---
    // initial에는 컴포넌트에 저장한 시작 값을 모두 준다. 자기 역할의 것만 읽는다.

    // 로드한 주 그래프가 name을 바로 선언하는지다. 경로면 거짓이다.
    bool DeclaresParameter(Name name) const noexcept;

    // 게임이 준 값을 적는다. 자료가 있으면 이름과 타입을 확인한다. 다음 갱신부터 쓴다. 이름은
    // 부르는 노드를 이은 경로여도 된다. 레이어 안에 아직 없는 이름은 기억했다가 레이어를 넣을 때
    // 넣는다. 오류: 없는 이름 NotFound, 다른 타입 TypeMismatch, 부르는 노드의 핀이 정하는 것
    // Unsupported, 할당 실패. 실패하면 앞의 값이 그대로다.
    Result<void> SetParameter(const AnimationGraphParameterValue& value) noexcept;
    // 다음 갱신에 쓸 값이다. 게임이 준 값, 시작 값, 선언의 기본값 가운데 앞의 것이다. 시작 값은
    // 재생 중이면 Start가 받은 것이고, 아니면 initial이다. 자료가 없으면 앞의 둘만 본다. 이름이
    // 없거나 타입이 다르면 비어 있다. 부르는 노드의 핀이 정하는 것은 마지막 갱신의 값이고, 재생하기
    // 전과 Name 타입은 비어 있다.
    Optional<AnimationGraphValue>
    FindParameter(Name name, AnimationValueType type,
                  Span<const AnimationGraphParameterValue> initial) const noexcept;
    // 게임이 준 값과 편집기의 값을 모두 버린다(다른 그래프를 넣었을 때).
    void ForgetParameters() noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 준 값을 모두 버리고 values로 바꾼다. 빠진 것은 다음 갱신부터 시작 값이나 기본값이다. 지금
    // 그래프와 맞지 않는 것도 알리지 않고 기억하며, 새 판이 시작할 때 다시 본다. 이름이 같고 타입이
    // 다른 값을 함께 둘 수 있다. 뒤에 SetParameter로 준 값이 이것을 덮는다. mesh는 재생 중이면
    // 있어야 한다.
    void ReplaceParameters(Array<AnimationGraphParameterValue>&& values,
                           const SkinnedMeshShared* mesh) noexcept;
#endif
    // 그래프와 맞지 않는 시작 값을 다음 Start가 다시 알린다.
    void OnInitialParametersChanged() noexcept {
        reportsInitialParameters_ = true;
    }

    // --- 레이어(19.8절) ---

    // changes를 한 묶음으로 고른다. 넣는 것은 PlaceLayers나 Start다. 오류: 자료가 있고 그런
    // 레이어가 있을 수 없음 NotFound, SkeletalMeshAnimationLayers::Choose의 오류. 그때는 그대로다.
    Result<void> ChooseLayers(Span<const SkeletalMeshLayerChange> changes) noexcept;
    // path에 고른 graph의 자료를 넣는다. 재생 중이고 이미 쓰고 있는 그래프의 새 판이면 바로 바꾼다.
    // 고르지 않은 그래프면 거짓이고 아무 일도 하지 않는다.
    bool SetLayerData(Name path, AssetId graph, SharedPtr<const AnimationGraphShared> data,
                      const SharedPtr<const SkinnedMeshShared>& mesh) noexcept;
    // 로드가 끝난 것을 바깥부터 인스턴스에 넣는다. 처음 넣어 거부된 것은 Warning을 내고 버린다.
    // 계약(ROCKS_ASSERT): 재생 중이다.
    void PlaceLayers(const SharedPtr<const SkinnedMeshShared>& mesh) noexcept;

    // 로드를 부탁하고 놓는 쪽이 쓴다.
    SkeletalMeshAnimationLayers& Layers() noexcept {
        return layers_;
    }

    // 로드를 기다리는 레이어가 있는지다.
    bool HasPendingLayers() const noexcept;
    // path에 고른 것이 자기나, 함께 바뀌거나 먼저 바뀔 것의 로드를 기다리는지다.
    bool IsLayerPending(Name path) const noexcept;
    // path에 마지막으로 고른 그래프다. 기본 그래프면 null이다.
    AssetId ChosenLayer(Name path) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // path에 고른 것이 어떻게 됐는지와 그 자리에서 도는 그래프다.
    AnimationLayerState DebugLayer(Name path) const noexcept;
#endif

    // 기억한 레이어를 로드한 뒤에 시작해야 하는지다. 이 그래프로 시작한 적이 있으면 기다리지
    // 않는다.
    bool WaitsForLayers() const noexcept {
        return !hasPlayed_ && HasPendingLayers();
    }

    // 바꾼 레이어가 다음 갱신에 끼워지기를 기다리는지다.
    bool IsPlacingLayers() const noexcept {
        return layersWaiting_;
    }

    // 앞의 호출 뒤로 바꾼 레이어를 끼운 갱신이 성공했는지다.
    bool TakePlacedLayers() noexcept {
        const bool placed = layersPlaced_;
        layersPlaced_ = false;
        return placed;
    }

    // 레이어에 넣은 그래프의 클립이다. 넣은 적이 없으면 비어 있다.
    const SharedPtr<const SkeletalMeshLayerClips>& LayerClips() const noexcept {
        return layerClips_;
    }

    // 마지막 갱신의 이벤트를 다 냈거나 진행 중인 구간이 없다. 물러난 레이어의 자료를 놓는다.
    void OnEventsSent() noexcept;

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
    // mesh와 연결하고 인스턴스를 만들어 로드한 레이어와 파라미터를 넣는다. 게임이 준 값 가운데
    // 그래프와 맞지 않는 것은 Warning을 내고 버린다. 오류: BindAnimationGraph의 오류, 할당 실패.
    // 그때 Fail을 부른다. randomSeed는 무작위 재생의 시드다. 계약(ROCKS_ASSERT): CanStart(*mesh)다.
    Result<void> Start(const SharedPtr<const SkinnedMeshShared>& mesh,
                       Span<const AnimationGraphParameterValue> initial,
                       uint64 randomSeed) noexcept;
    // error로 시작하지 못했다. 자료나 메시가 바뀔 때까지 CanStart가 거짓이다.
    void Fail(const SkinnedMeshShared& mesh, ErrorCode error) noexcept;

    // 마지막 Start 뒤로 Fail이 받은 오류다. 없으면 None이다.
    ErrorCode StartError() const noexcept {
        return startError_;
    }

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
    // AnimationGraphInstance::Evaluate와 같다. 실패하면 local과 channels는 그대로다.
    Result<void> Evaluate(const RequiredBones& required, const AnimationGraphEvaluation& options,
                          Span<Transform3f> local, PoseChannels& channels) noexcept;

private:
    // 경로의 앞이다. 주 재생이면 비어 있다.
    StringView PathRoot() const noexcept;
    // 시작 값의 이름이 자기 역할의 것인지다. 계약: 자료가 있다.
    bool OwnsInitial(Name name) const noexcept;

    struct WaitingRequest {
        Name name;
        AnimationTransitionRequestOptions options;
    };

    // data를 mesh와 연결한 것이다. 없으면 만든다. 오류: BindAnimationGraph의 오류, 할당 실패.
    Result<SharedPtr<const AnimationGraphBinding>>
    FindBinding(const SharedPtr<const AnimationGraphShared>& data,
                const SharedPtr<const SkinnedMeshShared>& mesh) noexcept;
    Result<void> FillParameters(const SkinnedMeshShared& mesh,
                                Span<const AnimationGraphParameterValue> initial) noexcept;
    // 편집기가 준 값이다. 게임의 빌드에서는 늘 비어 있다.
    Span<const AnimationGraphParameterValue> DebugValues() const noexcept;
    // values 가운데 주 그래프가 선언한 것을 values_에 쓴다. 맞지 않는 것은 건너뛴다.
    void FillDeclared(Span<const AnimationGraphParameterValue> values) noexcept;
    // 부르는 노드를 지나는 값을 인스턴스에 넣는다. 레이어를 넣은 뒤에 부른다.
    void ApplyPathParameters(const SkinnedMeshShared& mesh) noexcept;

    // 기다리던 것을 넣고, 쓰는 것이 바뀌었으면 참이다.
    bool PlaceWaitingLayers(const SharedPtr<const SkinnedMeshShared>& mesh) noexcept;
    // 쓰고 있는 것을 바깥부터 다시 넣는다. 인스턴스나 바깥 레이어가 새것이면 필요하다.
    void ReapplyLayers(const SharedPtr<const SkinnedMeshShared>& mesh) noexcept;
    // data가 비어 있으면 노드의 기본 그래프다. binding에는 data를 연결한 것을 적는다. 거부돼도
    // 적으므로, 쥐고 있으면 다시 넣을 때 또 연결하지 않는다.
    Result<AnimationLayerResult> PutLayer(const SharedPtr<const SkinnedMeshShared>& mesh, Name path,
                                          const SharedPtr<const AnimationGraphShared>& data,
                                          SharedPtr<const AnimationGraphBinding>& binding) noexcept;
    // layer의 graph를 넣지 못한 까닭을 편집기에 남긴다.
    void NoteRejected(const SkeletalMeshAnimationLayer& layer,
                      const Result<AnimationLayerResult>& put) noexcept;
    // 경로가 다른 레이어를 지나는지다. 그 레이어에 따라 있을 수도 없을 수도 있다.
    bool PassesLayer(Name path) const noexcept;
    // path의 바깥 레이어 가운데 바뀌기를 기다리는 것이 있는지다.
    bool IsLayerWaitingAround(Name path) const noexcept;
    Result<void> KeepLayerClips(const SharedPtr<const AnimationGraphShared>& data) noexcept;

    Allocator& allocator_;
    SkeletalMeshGraphRole role_;
    AssetId asset_;
    SharedPtr<const AnimationGraphShared> data_;
    SharedPtr<const AnimationGraphBinding> binding_;
    UniquePtr<AnimationGraphInstance> instance_;
    // 시작하지 못한 메시 사본의 번호다. 0이면 없다.
    uint64 failedMesh_ = 0;
    ErrorCode startError_ = ErrorCode::None;

    // 이 그래프로 시작한 적이 있다. 새 판을 넣어도 남는다.
    bool hasPlayed_ = false;

    // 게임이 준 값이다. 이름은 겹치지 않는다.
    Array<AnimationGraphParameterValue> given_;
#if ROCKS_WITH_EDITOR_DATA
    // ReplaceParameters가 받은 목록이다. 이름과 타입이 함께 같은 것은 없다.
    Array<AnimationGraphParameterValue> debugValues_{allocator_};
#endif
    // Start가 받은 시작 값 가운데 자기 역할의 것이다. 재생 중에 끼운 레이어도 이것을 쓴다.
    Array<AnimationGraphParameterValue> startValues_;
    // 재생 중이면 프로그램의 파라미터마다의 지금 값이다.
    Array<AnimationValueSlot> values_;
    bool reportsInitialParameters_ = true;
    bool invalidValueReported_ = false;
    // 레이어의 그래프와 맞지 않는다고 알린 경로다.
    Array<Name> reportedPaths_;

    SkeletalMeshAnimationLayers layers_;
    SharedPtr<const SkeletalMeshLayerClips> layerClips_;
    // 인스턴스에 넣었고 아직 성공한 갱신이 없다.
    bool layersWaiting_ = false;
    bool layersPlaced_ = false;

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
