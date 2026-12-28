#pragma once

#include "../../Preview/AnimationPreviewTimeline.h"
#include "AnimationCompositionChains.h"
#include "AnimationCompositionPlace.h"
#include "AnimationCompositionPreviewPath.h"

#include <AnimationRuntime/Composition/AnimationCompositionTimelineSection.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::editor {

// 재생할 판의 섹션과 시간이다. 가리키는 것은 SetContent 동안만 쓴다.
struct AnimationCompositionPlayContent {
    // 놓인 순서의 섹션이다. next는 에셋의 연결이다.
    Span<const AnimationCompositionTimelineSection> sections{};
    // 섹션마다의 항목 번호(AnimationCompositionEdits::SectionNumber)다. 수가 sections와 같다.
    // 이름을 바꾸거나 되돌려도 같은 섹션이면 같다.
    Span<const uint32> numbers{};
    // 에셋의 rateScale이다.
    float rateScale = 1.0f;
    // 한 프레임을 정하는 타임라인의 frame rate다.
    double frameRate = 30.0;
    // 지금 문서의 판인지다. 거짓이면 더 새 판이 오고 있다.
    bool isLatest = true;
};

// 컴포지션 미리 보기의 재생 상태다(Docs/Design/AnimationComposition 13.15.5절): 보는 길과 자리,
// 재생과 방향과 반복, 빠르기. 컴포넌트를 모른다. 자리를 옮기는 일은 모두 새 재생이므로, 옮긴 뒤에는
// NeedsStart가 참이고 부르는 쪽이 Place에서 재생을 시작한 뒤 Started를 부른다.
//
// 사용 예(프레임마다):
//   if (새 판이 왔으면) { (void)state.SetContent(content); }
//   if (state.NeedsStart()) { StartAt(state.Place()); state.Started(); }
//   component.SetAnimationCompositionPlayRate(handle, state.PlayRate());
//   ...진행한 뒤 컴포넌트가 알려 준 자리를...
//   const bool isContinuous = state.See(place);
//
// 스레드: UI 스레드 전용이다.
class AnimationCompositionPlayState final {
public:
    // 새 판을 기다리는 섹션이다.
    struct Waiting {
        uint32 number = 0;
        Optional<uint32> head;
        // 섹션으로는 이미 옮겼고 head의 사슬만 기다린다.
        bool hasMoved = false;
    };

    // 한 순간의 자리와 길과 재생이다. 섹션은 항목 번호로 적어 그 사이 판이 바뀌어도 쓸 수 있다.
    struct Moment {
        uint32 section = AnimationCompositionNoSection;
        // 길의 첫 섹션이다.
        uint32 head = AnimationCompositionNoSection;
        float time = 0.0f;
        Optional<Waiting> waiting;
        Optional<float> wantedTime;
        bool isAll = false;
        bool isPlaying = false;
    };

    explicit AnimationCompositionPlayState(Allocator& allocator) noexcept
        : sections_(allocator), numbers_(allocator), chains_(allocator), path_(allocator) {
    }

    // --- 판 ---
    // 새 판으로 바꾼다. 자리의 섹션과 길의 첫 섹션을 번호로 이어서 찾고, 새 판을 기다리던 섹션으로
    // 옮긴다. 성공하면 NeedsStart가 참이다. 오류: 섹션이 없거나 수가 다르면 InvalidArgument, 할당
    // 실패. 그때 앞의 판이 남는다.
    Result<void> SetContent(const AnimationCompositionPlayContent& content) noexcept;

    // 부르는 쪽이 자리를 옮긴 횟수다. 옮긴 곳이 있던 자리여도 는다. 재생과 새 판은 세지 않는다.
    uint32 MoveCount() const noexcept {
        return moveCount_;
    }

    // 재생할 판이 있는지다.
    bool HasContent() const noexcept {
        return !path_.IsEmpty();
    }

    // 움직일 수 있는지다. 에셋의 rateScale이 0이면 거짓이다.
    bool CanMove() const noexcept {
        return rateScale_ != 0.0f;
    }

    // 컴포지션의 길이(초)다. 판이 없으면 0이다.
    float Length() const noexcept {
        return sections_.IsEmpty() ? 0.0f : sections_.Last().end;
    }

    const AnimationCompositionChains& Chains() const noexcept {
        return chains_;
    }

    const AnimationCompositionPreviewPath& Path() const noexcept {
        return path_;
    }

    // 놓인 순서의 섹션이다. 다음 SetContent까지 유효하다.
    Span<const AnimationCompositionTimelineSection> Sections() const noexcept {
        return sections_.View();
    }

    // 섹션의 항목 번호다. 없는 섹션이면 AnimationCompositionNoSection이다.
    uint32 NumberOf(uint32 section) const noexcept;

    // --- 자리 ---
    const AnimationCompositionPlace& Place() const noexcept {
        return place_;
    }

    // 타임라인에 보일 시간이다. Place의 시간과 같고, Seek이 새 판을 기다리며 멈춰 있는 동안에만
    // 바란 시간이다.
    float ShownTime() const noexcept {
        return wantedTime_ && !isPlaying_ ? *wantedTime_ : place_.time;
    }

    // Place에서 재생을 새로 시작해야 하는지다.
    bool NeedsStart() const noexcept {
        return needsStart_;
    }

    // 재생을 새로 시작했다.
    void Started() noexcept {
        needsStart_ = false;
    }

    // 재생이 없어졌다(메시가 바뀌었거나 재생을 잃었다). 있던 자리에서 다시 시작하게 한다.
    void Lose() noexcept {
        needsStart_ = HasContent();
    }

    // 진행한 뒤의 자리를 적는다. 가는 방향의 끝이면 멈추고, 반복이면 반대쪽 끝에서 다시 시작하게
    // 한다. 앞 자리에서 이어서 왔으면 참이다. 길을 돌아왔으면 거짓이다. NeedsStart가 참이면 그
    // 자리는 옮기기 전의 재생의 것이므로 적지 않고 거짓을 준다.
    bool See(const AnimationCompositionPlace& place) noexcept;

    // 멈추고 seconds로 간다. 범위 밖은 끝에 맞추고, 유한하지 않은 값은 무시한다. 그 섹션이 길에
    // 없으면 그것이 든 첫 사슬을 본다. 판이 아직 없거나 판의 길이를 넘으면 그 시간을 기억했다가
    // 새 판에서 간다. 늘린 길이가 아직 로드되지 않았을 때다. 그동안 다른 곳으로 옮기면 버린다.
    void Seek(double seconds) noexcept;
    // 멈추고 frames만큼 길을 따라간다. 음수면 뒤로다.
    void Step(int32 frames) noexcept;
    // 멈추고 길의 처음이나 끝으로 간다.
    void ToStart() noexcept;
    void ToEnd() noexcept;

    // --- 섹션과 길. 재생하던 중이면 이어서 재생하고 멈춰 있으면 멈춘 채다 ---
    // number의 섹션으로 간다. 거꾸로 가는 중이면 섹션의 끝이다. head가 있으면 그 섹션에서 시작하는
    // 사슬을 보고, 없으면 길에 든 섹션일 때 길을 그대로 둔다. 지금 판에 없는 섹션이면 새 판을
    // 기다린다. 섹션은 있는데 head의 사슬이 아직 그것을 담지 않으면 먼저 옮겨 놓고, 담는 판이 오면
    // 그 사슬로 바꾼다. 그동안 부르는 쪽이 다른 곳으로 옮기면 버린다. 반복이 되감은 것은 옮긴 것이
    // 아니다.
    void GoToSection(uint32 number, const Optional<uint32>& head = {}) noexcept;
    // 연결을 무시하고 놓인 순서로 모두 본다. 시간이 가는 방향의 처음에서 시작한다. 멈춰 있으면
    // 시작이다.
    void PreviewAll() noexcept;

    // 지금 순간을 적는다. 잠시 다른 자리를 보이고 돌아올 때 쓴다.
    //
    // 사용 예:
    //   const AnimationCompositionPlayState::Moment before = state.Capture();
    //   state.Seek(1.5);
    //   state.Restore(before);   // 재생하던 중이었으면 이어서 재생한다
    Moment Capture() const noexcept;
    // moment로 돌아간다. 그 섹션이 없어졌으면 그 시간이다. 판이 없으면 아무 일도 하지 않는다.
    // 방향과 반복과 빠르기는 지금 것이다.
    void Restore(const Moment& moment) noexcept;

    bool IsPreviewingAll() const noexcept {
        return isAll_;
    }

    // --- 재생 ---
    bool IsPlaying() const noexcept {
        return isPlaying_ && CanMove();
    }

    AnimationPreviewDirection Direction() const noexcept {
        return direction_;
    }

    // direction으로 재생한다. 그쪽 끝에 멈춰 있으면 반대쪽 끝에서 시작한다. CanMove가 거짓이면
    // 방향만 바꾼다.
    void Play(AnimationPreviewDirection direction) noexcept;

    void Pause() noexcept {
        isPlaying_ = false;
    }

    bool IsLooping() const noexcept {
        return isLooping_;
    }

    void SetLooping(bool isLooping) noexcept;

    // 컴포넌트에 줄 배율이다. 방향만 정한다.
    float PlayRate() const noexcept {
        return direction_ == AnimationPreviewDirection::Forward ? 1.0f : -1.0f;
    }

    // 재생하면 시간이 앞으로 가는지다. 에셋의 rateScale이 음수면 방향과 반대다.
    bool MovesForward() const noexcept {
        return PlayRate() * rateScale_ >= 0.0f;
    }

    // 빠르기를 정한다. 진행할 시간에 곱한다. 오류: 유한하지 않거나 0 이하 InvalidArgument.
    Result<void> SetSpeed(double speed) noexcept;

    // realSeconds가 지난 이번 프레임에 진행할 시간(초)이다. 멈춰 있어도 0이 아니다. 후처리 그래프는
    // 계속 가기 때문이다.
    double AdvanceSeconds(double realSeconds) const noexcept;

private:
    // number의 섹션이다. 없으면 AnimationCompositionNoSection이다.
    uint32 FindNumber(uint32 number) const noexcept;
    // seconds가 놓인 섹션이다. 두 섹션이 만나는 시간은 뒤 섹션이고 끝을 넘으면 마지막 섹션이다.
    uint32 SectionAt(float seconds) const noexcept;
    // seconds의 자리다. 범위 밖은 끝에 맞춘다. 그 섹션이 길에 없으면 길을 바꾼다.
    AnimationCompositionPlace PlaceAt(float seconds) noexcept;
    // section을 지나는 길로 다시 짓는다. head가 지금도 그 섹션이 든 사슬의 처음이면 그것이고,
    // 아니면 section이 든 첫 사슬이다. 새 재생이 연결도 다시 준다.
    void ChoosePath(uint32 section, uint32 head) noexcept;
    Result<void> BuildPath(AnimationCompositionPreviewPath& out, uint32 section,
                           uint32 head) const noexcept;
    // section이 head(섹션의 번호)에서 시작하는 사슬에 들었는지다.
    bool IsInChain(uint32 section, uint32 head) const noexcept;
    // 기다리던 섹션과 사슬이 지금 판에 있는지다.
    bool IsReady(const Waiting& waiting) const noexcept;
    // 새 판에서 기다리던 섹션으로 옮긴다.
    void ResumeWaiting(bool isLatest) noexcept;
    // 부르는 쪽이 옮긴 것이다. 기다리던 섹션과 시간을 버린다.
    void MoveTo(const AnimationCompositionPlace& place) noexcept;
    // place에서 다시 시작한다. 기다리던 것은 그대로다.
    void RestartAt(const AnimationCompositionPlace& place) noexcept;
    // 시간이 가는 방향의 처음이다. 멈춰 있으면 시작이다.
    AnimationCompositionPlace PathEntry() const noexcept;
    // 가는 방향의 처음이다. 멈춰 있으면 시작이다.
    AnimationCompositionPlace EntryOf(uint32 section) const noexcept;
    // 길의 첫 섹션이다. 판이 없으면 AnimationCompositionNoSection이다.
    uint32 Head() const noexcept;

    Array<AnimationCompositionTimelineSection> sections_;
    Array<uint32> numbers_;
    AnimationCompositionChains chains_;
    AnimationCompositionPreviewPath path_;
    AnimationCompositionPlace place_{};
    Optional<Waiting> waiting_;
    // 새 판을 기다리는 시간이다. waiting_과 함께 있지 않다.
    Optional<float> wantedTime_;
    double speed_ = 1.0;
    double frameRate_ = 30.0;
    float rateScale_ = 1.0f;
    AnimationPreviewDirection direction_ = AnimationPreviewDirection::Forward;
    uint32 moveCount_ = 0;
    bool isPlaying_ = true;
    bool isLooping_ = true;
    bool isAll_ = false;
    bool needsStart_ = false;
    // 판이 오기 전에 자리를 고르지 않았다. 첫 판에서 길의 처음에 놓는다.
    bool startsAtEntry_ = true;
};

} // namespace rocks::editor
