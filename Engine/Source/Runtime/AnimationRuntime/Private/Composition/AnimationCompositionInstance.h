#pragma once

#include "AnimationCompositionHitPoint.h"

#include <AnimationRuntime/ClipEventDispatch.h>
#include <AnimationRuntime/ClipEventFilterContext.h>
#include <AnimationRuntime/ClipEventHit.h>
#include <AnimationRuntime/ClipEventStateTracker.h>
#include <AnimationRuntime/Composition/AnimationCompositionBlendStep.h>
#include <AnimationRuntime/Composition/AnimationCompositionEvent.h>
#include <AnimationRuntime/Composition/AnimationCompositionEventHit.h>
#include <AnimationRuntime/Composition/AnimationCompositionInertialRequests.h>
#include <AnimationRuntime/Composition/AnimationCompositionNoticeQueue.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlaySettings.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlaySource.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayStatus.h>
#include <AnimationRuntime/Composition/AnimationCompositionPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionRange.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionScope.h>
#include <AnimationRuntime/Composition/AnimationCompositionStart.h>
#include <AnimationRuntime/Composition/AnimationCompositionStretch.h>
#include <AnimationRuntime/Composition/AnimationCompositionSyncSource.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimeline.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeightSpan.h>
#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <AnimationRuntime/QueuedClipEvent.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Optional.h>
#include <Core/Result.h>

#include "AnimationCompositionPath.h"

namespace rocks {

class RandomStream;

namespace animation_composition_detail {

// "오지 않는 시각"이다.
inline constexpr double AnimationCompositionNever = NumericLimits<double>::Max();
// 들어온 시간이 없는 범위다. 경과 시간은 0 이상이라 어떤 범위와도 겹치지 않는다.
inline constexpr double AnimationCompositionNoRange = -1.0;

// 재생 하나가 한 프레임에 지나는 시간 범위의 한도다(6.6절).
inline constexpr uint32 MaxAnimationCompositionRanges = 1024;
// 즉시 이벤트의 처리기가 한 프레임에 위치를 옮길 수 있는 횟수다(6.6절).
inline constexpr uint32 MaxAnimationCompositionMoves = 8;

// 재생기가 시간을 흘리지 않고 이어서 즉시 이벤트를 처리할 수 있는 횟수다(6.6절).
inline constexpr uint32 MaxAnimationCompositionStationarySteps = 256;

// 블렌드의 시간과 커브가 쓸 수 있는 값인지다.
bool IsValidAnimationCompositionBlend(const AnimationCompositionPlayBlend& blend) noexcept;

// 재생 중인 컴포지션 하나다(Docs/Design/AnimationComposition 6.8절). 시각은 재생기의 시각(초)이고,
// 경과 시간은 시작점(start_)에 있던 시각(baseTime_)부터 잰다. 다른 재생을 모른다.
//
// 진행: FindMoment로 다음 즉시 이벤트의 시각을 찾고, 재생기가 고른 시각까지 AdvanceTo나 Arrive로
// 간다. 그래서 처리기를 부를 때 모든 재생이 같은 시각에 있다.
class AnimationCompositionInstance {
public:
    AnimationCompositionInstance(Allocator& allocator, AnimationCompositionHandle handle,
                                 const AnimationCompositionPlaySource& source,
                                 AnimationCompositionNoticeQueue& notices,
                                 AnimationCompositionInertialRequests& inertialRequests) noexcept;

    // 설정을 검사하고 시각 now에서 시작한다. 통지는 내지 않는다.
    Result<void> Start(const AnimationCompositionPlaySettings& settings, double now) noexcept;

    AnimationCompositionHandle Handle() const noexcept {
        return handle_;
    }

    const AnimationCompositionData& Data() const noexcept {
        return *source_.data;
    }

    const AnimationCompositionPlaySource& Source() const noexcept {
        return source_;
    }

    // 새로 시작한 재생의 블렌드 인이 관성 블렌드면 요청한다. Start가 성공하고 재생을 받아들인 뒤
    // 부른다.
    void RequestInertialBlendIn() noexcept;

    // 마지막으로 시작한 블렌드다. 새로 시작한 재생이면 블렌드 인이다. time은 관성 블렌드여도 설정한
    // 시간이다.
    const AnimationCompositionPlayBlend& CurrentBlend() const noexcept {
        return blend_;
    }

    AnimationCompositionPlayBlend AssetBlendOut() const noexcept;

    bool IsEnded() const noexcept {
        return ended_;
    }

    bool IsInterrupted() const noexcept {
        return phase_ == AnimationCompositionBlendPhase::Stopped;
    }

    bool IsActive() const noexcept {
        return !ended_ && phase_ == AnimationCompositionBlendPhase::In;
    }

    float WeightAt(double time) const noexcept;
    // 재생이 slot의 평가에 넘기는 값 가운데 가중과 블렌드다.
    void WriteBlend(double now, AnimationSlotPlayback& out) const noexcept;
    // WriteBlend가 넘긴 단계의 커브를 out 뒤에 덧붙인다. 오류: 할당 실패.
    Result<void> ShareBlendCurves(Array<SharedPtr<const TangentCurve>>& out) const noexcept;
    AnimationCompositionPosition Position() const noexcept;
    // 위치가 지금 섹션의 끝과 같은지다(7.1절 atSectionEnd).
    bool IsAtSectionEnd(const AnimationCompositionPosition& position) const noexcept;
    AnimationCompositionPlayStatus Status(double now) const noexcept;
    Result<void> CopyLinkOverrides(Array<AnimationCompositionLink>& out) const noexcept;

    // 조작이다. now는 이 재생이 와 있는 시각이다. 부르는 쪽이 통지 두 자리를 미리 잡는다.
    // Interrupt는 실패하지 않는다.
    void Interrupt(const AnimationCompositionPlayBlend& blend, double now) noexcept;
    Result<void> JumpToSection(Name section, double now) noexcept;
    Result<void> SetNextSection(Name section, Name next, double now) noexcept;
    Result<void> SetPosition(float seconds, bool fireEvents, double now) noexcept;
    Result<void> SetPlayRate(float rate) noexcept;
    Result<void> SetPaused(bool paused) noexcept;

    void BeginFrame(double now, AnimationCompositionRootMotionScope scope) noexcept;
    // limit까지 가는 동안 처음 만나는 즉시 이벤트를 찾는다. 재생은 움직이지 않는다.
    Result<void> FindMoment(double limit) noexcept;
    bool HasMoment() const noexcept {
        return hasMoment_;
    }

    // 찾은 즉시 이벤트의 시각이다. FindMoment의 limit을 넘지 않는다.
    double MomentTime() const noexcept {
        return moment_.time;
    }

    // 이번 프레임의 남은 시간에는 위치를 움직이지 않는다. 찾은 즉시 이벤트는 버린다.
    void Freeze() noexcept;

    // 즉시 이벤트의 처리기가 돌아왔다.
    void FinishHandling() noexcept {
        handling_ = false;
    }

    // 즉시 이벤트를 만나지 않고 time까지 간다. 블렌드가 끝나면 재생도 끝난다.
    Result<void> AdvanceTo(double time) noexcept;
    // 찾은 즉시 이벤트의 자리로 가서 그 자리와 시각 time을 새 시작점으로 삼는다. 부를 이벤트는
    // PopFire가 준다.
    Result<void> Arrive(double time) noexcept;
    // 진행 중인 즉시 구간 이벤트마다 Ticked를 부르게 한다.
    void QueueTicks() noexcept;
    bool PopFire(AnimationCompositionEvent& out) noexcept;

    // 이번 프레임의 일반 이벤트를 거르고 처리 목록을 만든다.
    Result<void> EndFrame(const ClipEventFilterContext& context, double now,
                          RandomStream& random) noexcept;
    // 시각 now에 바로 끝낸다.
    void EndNow(double now) noexcept;

    // 처리 목록에서 이벤트 하나를 꺼낸다. 없으면 거짓이다.
    bool PopEvent(AnimationCompositionEvent& out) noexcept;

    // 앞 프레임에 지나간 범위를 버린다. 프레임을 시작하지 못해도 다시 쓰이지 않게 한다.
    void ForgetSyncRanges() noexcept {
        syncRanges_.Clear();
    }

    // 이 재생이 이번 프레임에 동기 그룹을 이끌 수 있으면 그 자료다. now는 이 재생이 와 있는
    // 시각이다.
    Optional<AnimationCompositionSyncSource> SyncSource(double now) const noexcept;

    // 이번 프레임에 낸 움직임이다. 위치가 움직이지 않았으면 비어 있다.
    Optional<Transform3f> RootMotion() const noexcept;

    // 이번 프레임에 움직임을 낸 범위를 지나간 순서로 준다. 다음 BeginFrame까지 유효하다.
    Span<const AnimationCompositionRange> MotionRanges() const noexcept {
        return motionRanges_.View();
    }

    // 이번 프레임의 움직임을 버리고 남은 시간에도 내지 않는다. error로 범위를 담지 못했다고 알린다.
    void DropRootMotion(ErrorCode error) noexcept;

    // --- 다른 재생을 따르기(6.12절) ---

    // leader가 지나간 구간을 지나가기 시작하고, 지금 leader가 있는 자리로 간다. 섹션이 바뀌면
    // 알린다. 오류: 배율을 옮길 수 없으면 InvalidArgument, 할당 실패. 실패하면 그대로다.
    Result<void> Follow(const AnimationCompositionInstance& leader, double now) noexcept;
    // leader가 시작할 때까지 제자리에 머문다.
    void HoldForLeader(AnimationCompositionHandle leader) noexcept;
    // 지금 자리에서 시각 now부터 스스로 간다.
    void StopFollowing(double now) noexcept;
    // 가져왔지만 지나가지 않은 구간을 버린다. 버린 것이 있으면 다음에 leader의 자리로 옮긴다.
    void ForgetLeaderPath() noexcept;
    bool IsFollowing() const noexcept {
        return !leader_.IsNull();
    }

    AnimationCompositionHandle Leader() const noexcept {
        return leader_;
    }

    // leader가 확정한 구간을 가져온다. 오류: 할당 실패. 그때도 leader의 자리로는 간다.
    //
    // 계약: leader는 Leader()의 재생이다.
    Result<void> TakeLeaderPath(const AnimationCompositionInstance& leader, double now) noexcept;
    // 지나간 구간을 다른 재생이 가져가게 한다.
    void SealPath() noexcept;

    // 이번 프레임에 아직 구간을 다 지나가지 않았는지다.
    bool HasPathLeft() const noexcept {
        return IsFollowing() && !pathDone_ && !ended_;
    }

    bool IsPathStarted() const noexcept {
        return pathStarted_;
    }

    // 프레임의 끝 시각 time에서 구간을 지나가기 시작한다.
    void BeginPath(double time) noexcept;
    // 즉시 이벤트 하나를 만나거나 구간을 다 지나갈 때까지 간다. 부를 이벤트는 PopFire가 준다.
    Result<void> StepPath() noexcept;

private:
    using PointOrder = AnimationCompositionHitOrder;
    using EventPoint = AnimationCompositionHitPoint;

    // 진행 중인 즉시 구간 이벤트가 끝나는 자리다.
    struct StateEnd {
        EventPoint point;
        bool reachedEnd = false;
    };

    // 즉시 이벤트를 만나는 자리다.
    struct Moment {
        uint32 section = 0;
        EventPoint point;
        bool forward = true;
        double elapsed = 0.0;
        // 만나는 시각이다. 위치의 반올림 때문에 찾은 범위의 끝을 넘지 않게 맞춘 값이다.
        double time = 0.0;
        // 만난 범위에 들어온 경과 시간이다. 같은 범위인지 가릴 때 쓴다.
        double enteredAt = 0.0;
        // 그 범위가 새로 들어간 섹션인지다.
        bool fresh = false;
        // 그 자리에 놓인 즉시 이벤트까지 부르는지다. 거짓이면 벗어난 구간 이벤트의 끝만 부른다.
        bool reachesEvents = false;
    };

    // 즉시 이벤트 하나를 가리킨다. 구간 이벤트는 단일 클립의 이벤트처럼 클립과 번호가 같으면 같은
    // 것이다.
    struct ImmediateState {
        uint32 clip = 0;
        uint32 eventIndex = 0;
        uint64 instanceId = 0;
        bool present = false;
    };

    struct Fire {
        AnimationCompositionEventPhase phase = AnimationCompositionEventPhase::Triggered;
        uint32 clip = 0;
        uint32 eventIndex = 0;
        bool reachedEnd = false;
    };

    // 바뀐 블렌드 하나다. step의 커브는 curve가 쥔다.
    struct PastStep {
        AnimationCompositionBlendStep step;
        SharedPtr<const TangentCurve> curve;
    };

    // 따르는 재생의 자리다.
    struct FollowedPlace {
        uint32 section = 0;
        float position = 0.0f;
    };

    enum class FollowSync : uint8 {
        // leader가 아직 시작하지 않았다.
        AwaitsLeader,
        Synced,
        // 구간을 버렸다. leader의 자리로 옮겨야 한다.
        Skipped
    };

    // 시작
    Result<void> ReadBlend(const AnimationCompositionPlaySettings& settings, double now) noexcept;
    Result<void> ReadStart(const AnimationCompositionPlaySettings& settings) noexcept;

    // 위치
    float Speed() const noexcept;
    // 재생 배율과 그에 맞는 시간 늘이기를 정한다(5.5절). 재생을 시작한 뒤에는 실패하지 않는다.
    // 오류: 할당 실패이고 그때 그대로다.
    Result<void> SetSpeed(float playRate) noexcept;
    // 시작점의 즉시 이벤트를 처리하는 중이거나 아직 부를 것이 남았는지다. 그동안은 이벤트가 속한
    // 섹션에 있는 것으로 본다(8.2절).
    bool IsHandlingStart() const noexcept {
        const bool hasFires = !hasMoment_ && nextFire_ < fires_.Size();
        return elapsed_ == 0.0 && (handling_ || hasFires);
    }

    // 지금 자리를 새 시작점으로 삼는다.
    void Rebase() noexcept;
    // 시작점을 옮긴다. 아직 알리지 않은 섹션이 있으면 먼저 알린다.
    void MoveStart(uint32 section, float position, double now) noexcept;
    void ResetStartTime(double time) noexcept;
    // 위치를 그대로 두고 시각만 time으로 옮긴다.
    void ResetFrozenTime(double time) noexcept;
    // 끝나는 시간과 자동 블렌드 아웃의 시각을 다시 구한다.
    void UpdateBlendOutTime() noexcept;
    // 섹션 이동이나 연결 변경이 할 수 있는 상태인지다.
    Result<void> CheckCanMove() const noexcept;
    // 스스로 블렌드 아웃 중이면 다시 블렌드 인한다.
    void Reactivate(double now) noexcept;
    bool IsFresh(const AnimationCompositionRange& range) const noexcept;
    // 시작점의 섹션에 들어온 것을 아직 알리지 않았으면 알린다.
    void ReportEntry() noexcept;

    // 블렌드
    void SetSpan(const AnimationCompositionPlayBlend& blend, float from, float to,
                 double startTime) noexcept;
    // time까지 진행한 지금 블렌드다.
    AnimationCompositionBlendStep StepAt(double time) const noexcept;
    // 지금 블렌드의 본별 블렌드 프로필을 time에도 쓰는지다.
    bool UsesProfilesAt(double time) const noexcept;
    // 시각 time에 지금 블렌드를 바꾸기 전에, 본별 블렌드에 필요하면 앞 단계로 기억한다.
    void RememberStep(double time) noexcept;
    double BlendEndTime() const noexcept;
    void ReportBlendedIn(double time) noexcept;
    void BeginAutoBlendOut() noexcept;
    // 스스로 블렌드 아웃하는 데 재생이 더 걸리는 시간이다. 관성 블렌드면 바로 끝나므로 0이다.
    double AutoBlendOutSpan() const noexcept;
    // blend가 관성 블렌드면 이 재생의 그룹에 duration초를 요청한다.
    void RequestInertialBlend(const AnimationCompositionPlayBlend& blend, float duration) noexcept;
    // 이 재생이 끝나는 시각이다. 끝나지 않으면 AnimationCompositionNever다.
    double FinishTime() const noexcept;
    void End(double time) noexcept;

    // 진행
    // elapsed까지 지나간 범위를 모은다. cut이 있으면 그 자리에서 범위를 자른다.
    Result<void> Travel(double elapsed, const Moment* cut) noexcept;
    Result<void> Commit(const AnimationCompositionRange& range) noexcept;
    // found_의 일반 이벤트를 hits_에 옮긴다. includeStates가 거짓이면 구간 이벤트는 뺀다.
    Result<void> AcceptHits(bool includeStates) noexcept;
    // 멈춰 있는 자리의 범위다.
    AnimationCompositionRange StillRange() const noexcept;

    // 즉시 이벤트
    // 찾았지만 아직 가지 않은 즉시 이벤트를 버린다.
    void DropMoment() noexcept;
    Result<bool> FindMomentIn(const AnimationCompositionRange& range) noexcept;
    ImmediateState* FindState(uint32 clip, uint32 eventIndex) noexcept;
    // range의 시작에서 진행 중인 구간 이벤트가 found_ 안에서 끝나는 자리다. 끝나지 않으면 비어
    // 있다. 두 트랙이 같은 클립을 써서 겹치면 가장 늦은 끝이다. 떨어져 있거나 끝에서 다시 시작하는
    // 것은 세지 않는다.
    Optional<StateEnd> FindStateEnd(uint32 clip, uint32 eventIndex,
                                    const AnimationCompositionRange& range) const noexcept;
    Result<void> QueueFire(AnimationCompositionEventPhase phase, uint32 clip, uint32 eventIndex,
                           bool reachedEnd) noexcept;
    void QueueImmediateEnds() noexcept;
    // 진행 중인 일반 구간 이벤트를 모두 끝낸다. 자리는 EndFrame이 미리 잡으므로 실패하지 않는다.
    void EndStates() noexcept;

    // 따르기
    void StartFollowing(AnimationCompositionHandle leader) noexcept;
    // 따르는 재생이 배울 빠르기다.
    float FollowedRate() const noexcept;
    // 블렌드 아웃의 시각을 leader의 빠르기로 구하게 한다.
    void UseFollowRate() noexcept;
    // leader의 연결이 바뀌었으면 이름이 같은 섹션에 옮겨 적는다.
    void CopyLinks(const AnimationCompositionInstance& leader) noexcept;
    // leader의 자리에 대응하는 이 재생의 자리다.
    FollowedPlace PlaceOf(const AnimationCompositionInstance& leader, uint32 section,
                          float position) const noexcept;
    AnimationCompositionPathPiece
    PieceOf(const AnimationCompositionInstance& leader,
            const AnimationCompositionPathPiece& piece) const noexcept;
    void AddPiece(const AnimationCompositionPathPiece& piece, Result<void>& result) noexcept;
    // 시간을 쓰지 않고 자리를 옮긴다.
    void PlaceOnPath(uint32 section, float position, bool enters) noexcept;
    // 지금 자리에서 end까지 간다. 즉시 이벤트를 만나 멈췄으면 참이다. 처음 난 오류를 result에
    // 적는다.
    bool WalkPiece(float end, Result<void>& result) noexcept;
    void ArriveOnPath(const Moment& moment) noexcept;
    Result<void> PassRange(const AnimationCompositionRange& range) noexcept;
    // 지금 자리에서 길이가 0인 구간을 지나간다. 일반 이벤트만 모으고, 즉시 이벤트는 다음에 움직일
    // 때 본다.
    Result<void> PassPlace() noexcept;
    Result<void> TakeRange(const AnimationCompositionRange& range) noexcept;
    // 구간을 다 지나간 뒤 블렌드를 진행한다.
    void FinishPath() noexcept;
    // 지나간 구간을 적는다.
    void AddPathRange(const AnimationCompositionRange& range) noexcept;
    // 지금 시작점으로 옮긴 것을 적는다.
    void AddPathMove() noexcept;
    // 섹션에 들어갔다고 알리고 아직 움직이지 않았으면 그 자리를 적는다.
    void AddPathEntry() noexcept;

    const ClipEvent& EventAt(uint32 clip, uint32 eventIndex) const noexcept;
    void Notify(AnimationCompositionNoticeKind kind, Name section = {}) noexcept;

    AnimationCompositionHandle handle_;
    AnimationCompositionPlaySource source_;
    AnimationCompositionNoticeQueue& notices_;
    AnimationCompositionInertialRequests& inertialRequests_;
    AnimationCompositionTimeline timeline_;

    // 배율은 SetSpeed로만 바꾼다.
    AnimationCompositionStart start_;
    AnimationCompositionStretch stretch_;
    double baseTime_ = 0.0;
    // 시작점부터 이미 진행한 경과 시간이다.
    double elapsed_ = 0.0;
    // 마지막으로 모은 범위의 섹션을 떠나는 경과 시간이다. 모은 것이 없으면
    // AnimationCompositionNever다.
    double leavesAt_ = 0.0;
    // 마지막으로 모은 범위의 섹션에 들어온 경과 시간이다. 모은 것이 없으면
    // AnimationCompositionNoRange다.
    double lastEnteredAt_ = 0.0;
    float playRate_ = 1.0f;
    bool paused_ = false;
    // 끝에서 스스로 블렌드 아웃하는지다(재생할 때 덮어쓴 값, 없으면 에셋 값).
    bool autoBlendOut_ = true;
    // 시작점의 섹션에 들어온 것을 아직 알리지 않았다.
    bool entryPending_ = false;

    AnimationCompositionBlendPhase phase_ = AnimationCompositionBlendPhase::In;
    // 마지막으로 시작한 블렌드와 그 가중 변화다. span_의 커브는 blend_가 쥔다.
    AnimationCompositionPlayBlend blend_;
    AnimationCompositionWeightSpan span_;
    // 끝나기 전에 바뀐 앞 블렌드들이다. 오래된 것부터 놓는다(7.3절). 프로필을 쓰는 블렌드가 없으면
    // 비어 있다.
    InlineArray<PastStep, MaxAnimationCompositionBlendSteps - 1> pastSteps_;
    bool blendedInReported_ = false;
    // 자동 블렌드 아웃을 시작하는 시각과 걸리는 시간이다. 없으면 AnimationCompositionNever다.
    double blendOutAt_ = 0.0;
    double blendOutTime_ = 0.0;
    bool ended_ = false;
    // 끝난 순간의 가중이다.
    float endWeight_ = 0.0f;

    AnimationCompositionRootMotionScope scope_ = AnimationCompositionRootMotionScope::None;
    RootMotionAccumulator rootMotion_;
    // 범위를 담지 못해 이번 프레임의 움직임을 버렸다.
    bool motionDropped_ = false;
    // 이번 프레임에 지나온 가중 가운데 가장 큰 값이다. 이벤트를 거를 때 쓴다(8.1절).
    float peakWeight_ = 0.0f;
    uint32 frameRanges_ = 0;
    uint32 frameMoves_ = 0;
    // 이번 프레임의 남은 시간을 버린다(처리기가 너무 많이 옮겼다).
    bool frozen_ = false;
    bool rangesDropped_ = false;

    bool hasImmediateEvents_ = false;
    bool hasMoment_ = false;
    Moment moment_;
    // 시작점의 바로 앞, 바로 뒤에 놓인 즉시 이벤트를 이미 불렀다. 앞뒤는 타임라인 순서라 배율의
    // 부호가 바뀌어도 뜻이 같다.
    bool firedBeforeStart_ = false;
    bool firedAfterStart_ = false;
    // 위치를 옮긴 뒤 아직 즉시 구간 이벤트를 맞춰 보지 않았다.
    bool positionChanged_ = true;
    // 지금 즉시 이벤트를 처리하는 중이다.
    bool handling_ = false;
    Array<Fire> fires_;
    usize nextFire_ = 0;
    Array<ImmediateState> immediateStates_;
    uint64 nextImmediateInstance_ = 1;

    Array<AnimationCompositionRange> ranges_;
    // 이번 프레임에 지나간 범위 모두다. 동기 마커가 있을 때만 모은다.
    Array<AnimationCompositionRange> syncRanges_;
    // 이번 프레임에 rootMotion_에 넣은 범위다(8.6절).
    Array<AnimationCompositionRange> motionRanges_;
    Array<AnimationCompositionEventHit> found_;
    // 이번 프레임에 지나간 일반 이벤트다.
    Array<AnimationCompositionEventHit> hits_;
    Array<QueuedClipEvent> queue_;
    ClipEventStateTracker tracker_;
    ClipEventDispatch dispatch_;
    // 재생이 끝나면서 끝난 구간 이벤트다. dispatch_ 뒤에 부른다.
    ClipEventDispatch endDispatch_;
    // PopEvent가 꺼내는 자리다.
    uint32 eventList_ = 0;
    usize eventIndex_ = 0;

    // 이 재생이 지나간 구간이다.
    AnimationCompositionPath path_;
    // 처음 시작한 자리다.
    FollowedPlace firstPlace_;
    // 섹션에 들어갔다고 알린 뒤 구간을 적지 않았다.
    bool pathEntered_ = false;
    // 자동 블렌드 아웃을 되살리는 조작과 연결 변경의 횟수다.
    uint32 revivals_ = 0;
    uint32 linkChanges_ = 0;

    // 따르는 재생이다. 없으면 null이고 아래는 뜻이 없다.
    AnimationCompositionHandle leader_;
    FollowSync followSync_ = FollowSync::Synced;
    // 다음에 가져올 leader의 구간 번호다.
    uint64 nextPathNumber_ = 0;
    // leader가 이미 들어간 섹션에서 따르기 시작했다. 다음 구간의 들어간 표시는 알리지 않는다.
    bool skipsEntry_ = false;
    uint32 seenRevivals_ = 0;
    Optional<uint32> seenLinks_;
    float followRate_ = 0.0f;
    // leader가 끝났다. 구간을 다 지나가면 스스로 간다.
    bool followEnds_ = false;
    bool followReachedEnd_ = false;
    // 아직 지나가지 않은 구간(이 재생의 섹션 번호)과, 다 지나간 뒤의 자리다.
    Array<AnimationCompositionPathPiece> script_;
    usize nextPiece_ = 0;
    FollowedPlace followTarget_;
    bool hasFollowTarget_ = false;
    // 이번 프레임의 구간을 지나가기 시작했는지와 다 지나갔는지다.
    bool pathStarted_ = false;
    bool pathDone_ = false;
    // 이번 프레임에 통지를 넣지 못한 오류다. EndFrame이 돌려준다.
    ErrorCode noticeFailure_ = ErrorCode::None;
};

} // namespace animation_composition_detail

} // namespace rocks
