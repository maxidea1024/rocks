#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <AnimationRuntime/ClipEventFilterContext.h>
#include <AnimationRuntime/Composition/AnimationCompositionEvent.h>
#include <AnimationRuntime/Composition/AnimationCompositionInertialRequest.h>
#include <AnimationRuntime/Composition/AnimationCompositionInertialRequests.h>
#include <AnimationRuntime/Composition/AnimationCompositionLink.h>
#include <AnimationRuntime/Composition/AnimationCompositionNotice.h>
#include <AnimationRuntime/Composition/AnimationCompositionNoticeQueue.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlaySettings.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlaySource.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayStatus.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionScope.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSourceList.h>
#include <AnimationRuntime/Composition/AnimationCompositionSyncSource.h>
#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

class RandomStream;
struct AnimationSlotSnapshot;

namespace animation_composition_detail {

class AnimationCompositionInstance;

} // namespace animation_composition_detail

// 메시 하나의 컴포지션 재생을 모두 관리한다(Docs/Design/AnimationComposition 6.8절). 컴포넌트,
// World, 에셋 로드를 모르고 게임 처리기를 부르지 않는다. 부르는 쪽이 이벤트와 통지를 하나씩 꺼내
// 간다. 꺼내는 사이에는 어떤 함수를 불러도 된다.
//
// 사용 예(한 프레임):
//   if (auto begun = player.BeginFrame(delta, scope); !begun) { return begun; }
//   AnimationCompositionEvent event;
//   while (player.NextImmediateEvent(event)) { Call(event); }
//   if (auto ended = player.EndFrame(filter, random); !ended) { Log(ended.Error()); }
//   ... // CollectSlot과 EvaluateAnimationSlot으로 pose를 평가한다
//   while (player.NextEvent(event)) { Call(event); }
//   AnimationCompositionNotice notice;
//   while (player.NextNotice(notice)) { Call(notice); }
//
// 프레임 밖에서 조작 함수를 불렀으면 NextImmediateEvent와 NextNotice를 바로 비운다.
//
// 오류(조작 함수 공통): 끝난 재생이면 StaleHandle, 끊긴 재생에 할 수 없는 일이면 Unsupported, 값이
// 잘못되면 InvalidArgument, 없는 섹션이면 NotFound, 할당 실패는 그 오류다. 실패하면 상태는
// 그대로다. 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 스레드에서만 쓴다.
class ROCKS_ANIMATIONRUNTIME_API AnimationCompositionPlayer {
public:
    explicit AnimationCompositionPlayer(Allocator& allocator) noexcept;
    ~AnimationCompositionPlayer() noexcept;

    AnimationCompositionPlayer(const AnimationCompositionPlayer&) = delete;
    AnimationCompositionPlayer& operator=(const AnimationCompositionPlayer&) = delete;

    // source를 재생하고 6.3절의 규칙으로 다른 재생을 끊는다. 끊긴 재생은 새 재생의 블렌드로
    // 내려간다. handle은 미리 만들어 둔 핸들이고 비어 있으면 새로 만든다. 핸들을 만든 차례가 요청한
    // 차례다: handle보다 나중에 만든 핸들의 재생은 끊지 않는다. root motion이 있는 재생을 늦게
    // 시작할 때는 root motion이 있는 나중 재생이 없는지 부르는 쪽이 먼저 본다.
    //
    // 계약(ROCKS_ASSERT): source의 data와 binding은 비어 있지 않고, handle은 이 재생기에 없다.
    Result<AnimationCompositionHandle> Play(const AnimationCompositionPlaySource& source,
                                            const AnimationCompositionPlaySettings& settings = {},
                                            AnimationCompositionHandle handle = {}) noexcept;

    // 재생을 끊는다(6.4절). blendOut이 없으면 에셋의 블렌드 아웃이다.
    Result<void> Stop(AnimationCompositionHandle handle,
                      const Optional<AnimationCompositionPlayBlend>& blendOut = {}) noexcept;
    Result<void> StopGroup(Name slotGroup,
                           const Optional<AnimationCompositionPlayBlend>& blendOut = {}) noexcept;
    Result<void> StopAll(const Optional<AnimationCompositionPlayBlend>& blendOut = {}) noexcept;

    // 섹션의 시작(역재생이면 끝)으로 간다.
    Result<void> JumpToSection(AnimationCompositionHandle handle, Name section) noexcept;
    // section 다음에 갈 섹션을 이 재생에서만 바꾼다. next가 비어 있으면 연결을 끊는다.
    Result<void> SetNextSection(AnimationCompositionHandle handle, Name section,
                                Name next) noexcept;
    // seconds가 놓인 섹션으로 간다. fireEvents면 두 위치 사이의 일반 이벤트가 다음 EndFrame에
    // 들어간다.
    Result<void> SetPosition(AnimationCompositionHandle handle, float seconds,
                             bool fireEvents) noexcept;
    Result<void> SetPlayRate(AnimationCompositionHandle handle, float rate) noexcept;
    Result<void> SetPaused(AnimationCompositionHandle handle, bool paused) noexcept;

    // --- 다른 재생을 따르기(6.12절) ---

    // handle이 leader가 지나가는 구간을 그대로 지나가게 하고, leader의 지금 자리로 옮긴다.
    // leaderPlayer는 leader가 있는 재생기이고 이 재생기여도 된다. 따르는 동안 자리, 연결, 배율,
    // 일시정지를 바꾸는 함수는 Unsupported다. leader가 끝나면 저절로 풀린다.
    //
    // leader가 다른 재생기에 있으면 프레임마다 BeginFrame 앞에서 TakeLeaderPath를 부른다:
    //   (void)player.TakeLeaderPath(handle, leaderPlayer);
    //   if (auto begun = player.BeginFrame(delta, scope); !begun) { return begun; }
    //
    // 어느 쪽이 블렌드 아웃 중이어도 된다. 오류: 자기 자신이면 InvalidArgument, 이 재생기 안에서
    // 관계가 고리가 되면 CycleDetected다. 여러 재생기에 걸친 고리는 부르는 쪽이 막는다.
    Result<void> Follow(AnimationCompositionHandle handle,
                        const AnimationCompositionPlayer& leaderPlayer,
                        AnimationCompositionHandle leader) noexcept;
    // 아직 시작하지 않은 leader를 기다린다. 그동안 제자리에 머물고 블렌드만 흐른다. leader가
    // 시작하면 시작한 자리부터 함께 간다. leader는 null이 아니다.
    Result<void> HoldForLeader(AnimationCompositionHandle handle,
                               AnimationCompositionHandle leader) noexcept;
    // leaderPlayer에 있는 leader가 확정한 구간을 가져온다. 다음 프레임에 지나간다. 오류: leader를
    // 찾지 못하면 NotFound다. 할당에 실패하면 그 오류이고 leader의 자리로 바로 옮겨진다.
    //
    // 계약(ROCKS_ASSERT): handle은 따르는 중이고 leader는 이 재생기에 없다.
    Result<void> TakeLeaderPath(AnimationCompositionHandle handle,
                                const AnimationCompositionPlayer& leaderPlayer) noexcept;
    // 따르기를 그만두고 지금 자리에서 스스로 간다. 따르지 않는 재생이면 아무 일도 하지 않는다.
    Result<void> StopFollowing(AnimationCompositionHandle handle) noexcept;
    // 시간을 진행하지 않은 프레임에 TakeLeaderPath 다음에 부른다. 가져온 구간을 지나가지 않고
    // 다음에 leader의 자리로 옮긴다. leader가 움직이지 않았으면 아무 일도 하지 않는다.
    void ForgetLeaderPaths() noexcept;
    // 지금까지 지나간 구간을 다른 재생기가 가져가게 한다. EndFrame이 부르므로, 그 뒤에 옮긴 것을
    // 같은 프레임에 보이게 할 때만 부른다.
    void SealPaths() noexcept;

    // 재생의 지금 상태다. 끝난 재생이면 비어 있다.
    Optional<AnimationCompositionPlayStatus> Find(AnimationCompositionHandle handle) const noexcept;
    // 재생 중에 바꾼 연결을 섹션 순서로 out에 담는다. 에셋과 같아진 연결은 빠진다.
    Result<void> CopyLinkOverrides(AnimationCompositionHandle handle,
                                   Array<AnimationCompositionLink>& out) const noexcept;
    // slotGroup에서 활성인 재생 가운데 가장 나중에 시작한 것이다. slotGroup이 None이면 모든 슬롯
    // 그룹에서 찾는다(UE GetCurrentActiveMontage). 없으면 null이다.
    AnimationCompositionHandle Active(Name slotGroup) const noexcept;
    // 끝나지 않은 재생이 하나도 없는지다.
    bool IsIdle() const noexcept;
    // root motion이 있는 재생이 있는지다. 블렌드 아웃 중인 재생도 센다.
    bool HasRootMotion() const noexcept;
    // root motion이 있는 활성 재생이 있는지다. 일시정지했거나 섹션 끝에 머문 재생도 센다.
    bool HasActiveRootMotion() const noexcept;

    // 시간 delta(초)만큼 진행을 시작한다. 실패하면 시간이 흐르지 않고 프레임도 시작하지 않는다.
    //
    // 계약(ROCKS_ASSERT): delta는 0 이상이고 유한하다. 앞 프레임을 EndFrame으로 마쳤다.
    Result<void> BeginFrame(double delta, AnimationCompositionRootMotionScope scope) noexcept;
    // 시간을 진행해 다음 즉시 이벤트를 준다. 없으면 거짓이다. 프레임 안에서는 거짓이 나올 때까지
    // 불러야 시간이 모두 흐른다. 프레임 밖에서는 끊긴 재생의 즉시 구간 이벤트의 끝만 준다.
    bool NextImmediateEvent(AnimationCompositionEvent& out) noexcept;
    // 모은 일반 이벤트를 context로 거른다. context의 instanceWeight는 재생의 가중으로 바꿔 쓴다.
    // 프레임 도중의 할당 실패도 여기서 돌려준다. 실패해도 시간과 블렌드는 정확하고 프레임은 끝난다.
    //
    // 계약(ROCKS_ASSERT): NextImmediateEvent가 거짓을 돌려준 뒤다.
    Result<void> EndFrame(const ClipEventFilterContext& context, RandomStream& random) noexcept;

    // EndFrame이나 EndAll이 만든 이벤트를 하나씩 준다. 없으면 거짓이다.
    bool NextEvent(AnimationCompositionEvent& out) noexcept;
    // 쌓인 통지를 6.7절의 순서로 하나씩 준다. 없으면 거짓이다.
    bool NextNotice(AnimationCompositionNotice& out) noexcept;

    // slot을 쓰는 재생을 시작한 순서로 out에 담는다. out은 시작할 때 비운다. 가리키는 자료는 다음
    // BeginFrame까지 유효하다.
    Result<void> CollectSlot(Name slot, Array<AnimationSlotPlayback>& out) const noexcept;

    // CollectSlot과 같은 재생을 담고, 가리키는 자료를 out이 함께 쥐게 한다. 평가가 다음 BeginFrame
    // 뒤에 올 수 있을 때 쓴다. 오류: 할당 실패. 그때 out은 비어 있다.
    Result<void> SnapshotSlot(Name slot, AnimationSlotSnapshot& out) const noexcept;

    // 끝나지 않은 재생의 자료를 시작한 순서로 out에 담는다. out은 시작할 때 비운다. 오류: 할당
    // 실패.
    Result<void> CollectSources(Array<AnimationCompositionPlaySource>& out) const noexcept;

    // 재생 하나의 자료다. 끝난 재생이면 비어 있다.
    Optional<AnimationCompositionPlaySource>
    FindSource(AnimationCompositionHandle handle) const noexcept;

    // 끝나지 않은 재생의 핸들을 시작한 순서로 out에 담는다. out은 시작할 때 비운다. 오류: 할당
    // 실패.
    Result<void> CollectHandles(Array<AnimationCompositionHandle>& out) const noexcept;

    // 동기 그룹을 이끌 재생을 시작한 순서로 out에 담는다(AnimationGraph 18.9절). 블렌드 아웃 중이고
    // 이번 프레임에 위치가 움직인 재생만이다. out은 시작할 때 비운다. EndFrame 뒤에 부르고,
    // 가리키는 자료는 다음 조작이나 BeginFrame까지 유효하다. 오류: 할당 실패.
    Result<void> CollectSyncSources(Array<AnimationCompositionSyncSource>& out) const noexcept;

    // 관성 블렌드로 동작을 바꾼 그룹마다의 요청이다(7.4절). pose를 평가한 뒤 PoseInertializer에
    // 넘기고 ClearInertialRequests로 비운다. 비우지 않으면 쌓이며, 그룹마다 마지막 요청만 남는다.
    // 가리키는 자료는 다음 조작이나 BeginFrame까지 유효하다.
    Span<const AnimationCompositionInertialRequest> InertialRequests() const noexcept {
        return inertialRequests_.View();
    }

    void ClearInertialRequests() noexcept {
        inertialRequests_.Clear();
    }

    // 이번 프레임에 재생 하나가 낸 root motion(component 공간)이다. 이번 프레임에 끝난 재생도 다음
    // BeginFrame까지 찾을 수 있다. 위치가 움직이지 않았거나 BeginFrame의 scope 밖이면 비어 있다.
    // 위치가 움직였으면 rootMotion.enable이 꺼진 클립을 지나도 항등이 들어 있다(UE와 같다).
    Optional<Transform3f> RootMotion(AnimationCompositionHandle handle) const noexcept;

    // 이번 프레임에 모은 움직임을 재생을 시작한 순서로 이어 붙인다. 가중은 곱하지 않는다. 움직인
    // 재생이 없으면 비어 있다. scope가 ActiveOnly일 때 쓴다.
    Optional<Transform3f> CombinedRootMotion() const noexcept;

    // 이번 프레임에 움직임을 낸 재생을 시작한 순서로 out 뒤에 더한다(8.6절). RootMotion이나
    // CombinedRootMotion을 읽기 전에 부른다: 항목을 담을 메모리가 없는 재생은 이번 프레임의
    // 움직임을 버리고 Warning을 남긴다. 그래서 목록에 없는 움직임이 나가지 않는다.
    void CollectRootMotionSources(AnimationCompositionRootMotionSourceList& out) noexcept;

    // 모든 재생을 바로 끝낸다(컴포넌트가 사라지거나 메시가 바뀔 때). 프레임 안에서 부르면 그
    // 프레임도 끝난다. 그 뒤 NextImmediateEvent, NextEvent, NextNotice를 비우면 진행 중이던 구간
    // 이벤트의 끝과 Ended가 나온다. 앞서 모은 일반 이벤트는 버린다.
    void EndAll() noexcept;

private:
    using Instance = animation_composition_detail::AnimationCompositionInstance;

    // 끝나지 않은 재생이다. 없으면 nullptr이다.
    Instance* FindLive(AnimationCompositionHandle handle) const noexcept;
    // 이번 프레임에 끝난 재생도 찾는다.
    Instance* FindAny(AnimationCompositionHandle handle) const noexcept;
    // from에서 leader를 거슬러 올라가면 to가 나오는지다.
    bool LeadsTo(AnimationCompositionHandle from, AnimationCompositionHandle to) const noexcept;
    // 따르는 재생 하나를 진행한다. 남은 것이 없으면 진행을 마친다.
    void StepFollower() noexcept;
    Result<void> ShareSources(AnimationSlotSnapshot& out) const noexcept;
    Result<void> StopMatching(const Optional<Name>& slotGroup,
                              const Optional<AnimationCompositionPlayBlend>& blendOut) noexcept;
    // 다음 즉시 이벤트까지, 없으면 프레임 끝까지 모든 재생을 진행한다.
    void Step() noexcept;
    void RecordFailure(const Result<void>& result) noexcept;

    enum class Stage : uint8 {
        Idle,
        Advancing,
        // 따르지 않는 재생은 프레임의 끝에 있고, 따르는 재생이 구간을 지나가는 중이다.
        Following,
        Advanced
    };

    Allocator& allocator_;
    Array<UniquePtr<Instance>> instances_;
    animation_composition_detail::AnimationCompositionNoticeQueue notices_;
    animation_composition_detail::AnimationCompositionInertialRequests inertialRequests_;
    // 지금까지 진행한 시각과 이번 프레임이 끝나는 시각(초)이다.
    double now_ = 0.0;
    double frameEnd_ = 0.0;
    // 시각이 흐르지 않은 채 이어서 즉시 이벤트를 만난 횟수다(6.6절).
    uint32 stationarySteps_ = 0;
    Stage stage_ = Stage::Idle;
    AnimationCompositionRootMotionScope scope_ = AnimationCompositionRootMotionScope::None;
    ErrorCode failure_ = ErrorCode::None;
};

} // namespace rocks
