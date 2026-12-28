#include "AnimationCompositionPlayState.h"

#include "../../Preview/AnimationPreviewClock.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::editor {

Result<void>
AnimationCompositionPlayState::SetContent(const AnimationCompositionPlayContent& content) noexcept {
    if (content.sections.IsEmpty() || content.sections.Size() != content.numbers.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = sections_.GetAllocator();
    AnimationCompositionPlayState next(allocator);
    if (auto copied = next.sections_.TryAppend(content.sections); !copied) {
        return copied;
    }

    if (auto copied = next.numbers_.TryAppend(content.numbers); !copied) {
        return copied;
    }

    if (auto built = next.chains_.Build(content.sections); !built) {
        return built;
    }

    // 섹션이 남았으면 그 안의 가까운 자리다. 없어졌으면 시간으로 찾는다.
    const float time = math::Clamp(place_.time, 0.0f, next.Length());
    AnimationCompositionPlace place;
    place.section = next.FindNumber(NumberOf(place_.section));
    place.section =
        place.section == AnimationCompositionNoSection ? next.SectionAt(time) : place.section;
    place.time =
        math::Clamp(time, next.sections_[place.section].start, next.sections_[place.section].end);
    next.isAll_ = isAll_;
    next.isLooping_ = isLooping_;
    if (auto built = next.BuildPath(next.path_, place.section, next.FindNumber(NumberOf(Head())));
        !built) {
        return built;
    }

    sections_ = Move(next.sections_);
    numbers_ = Move(next.numbers_);
    chains_ = Move(next.chains_);
    path_ = Move(next.path_);
    place_ = place;
    rateScale_ = content.rateScale;
    frameRate_ = content.frameRate;
    needsStart_ = true;
    if (waiting_) {
        const Waiting waiting = *waiting_;
        waiting_.Reset();
        if (FindNumber(waiting.number) != AnimationCompositionNoSection) {
            GoToSection(waiting.number, waiting.head);
        } else if (!content.isLatest) {
            waiting_ = waiting;
        }
    }

    return Result<void>::Success();
}

uint32 AnimationCompositionPlayState::NumberOf(uint32 section) const noexcept {
    return section < numbers_.Size() ? numbers_[section] : AnimationCompositionNoSection;
}

bool AnimationCompositionPlayState::See(const AnimationCompositionPlace& place) noexcept {
    const uint32 step = path_.StepOf(place.section);
    if (step == AnimationCompositionNoSection) {
        // 길을 다시 짓지 못했다(ChoosePath).
        place_ = place;
        return false;
    }

    const bool isForward = MovesForward();
    const uint32 lastStep = path_.StepOf(place_.section);
    const bool isOnward = isForward ? place.time >= place_.time : place.time <= place_.time;
    const bool isContinuous =
        step == lastStep ? isOnward : (isForward ? step > lastStep : step < lastStep);
    place_ = place;
    if (isPlaying_ && path_.IsAtEnd(place_, isForward)) {
        // 순환이 중간으로 돌아가는 길을 거꾸로 갈 때만 반복인데도 끝이 있다.
        if (isLooping_) {
            MoveTo(isForward ? path_.Start() : path_.End());
        } else {
            isPlaying_ = false;
        }
    }

    return isContinuous;
}

void AnimationCompositionPlayState::Seek(double seconds) noexcept {
    if (!math::IsFinite(seconds)) {
        return;
    }

    isPlaying_ = false;
    if (!HasContent()) {
        waiting_.Reset();
        place_.time = static_cast<float>(math::Max(seconds, 0.0));
        return;
    }

    const float time = math::Clamp(static_cast<float>(seconds), 0.0f, Length());
    const uint32 section = SectionAt(time);
    if (!path_.Contains(section)) {
        ChoosePath(section, AnimationCompositionNoSection);
    }

    MoveTo({.section = section, .time = time});
}

void AnimationCompositionPlayState::Step(int32 frames) noexcept {
    isPlaying_ = false;
    if (HasContent()) {
        MoveTo(path_.Step(place_, frames, frameRate_));
    }
}

void AnimationCompositionPlayState::ToStart() noexcept {
    isPlaying_ = false;
    if (HasContent()) {
        MoveTo(path_.Start());
    }
}

void AnimationCompositionPlayState::ToEnd() noexcept {
    isPlaying_ = false;
    if (HasContent()) {
        MoveTo(path_.End());
    }
}

void AnimationCompositionPlayState::GoToSection(uint32 number,
                                                const Optional<uint32>& head) noexcept {
    const uint32 section = FindNumber(number);
    if (section == AnimationCompositionNoSection) {
        waiting_ = Waiting{.number = number, .head = head};
        return;
    }

    if (head) {
        isAll_ = false;
        ChoosePath(section, FindNumber(*head));
    } else if (!path_.Contains(section)) {
        ChoosePath(section, AnimationCompositionNoSection);
    }

    MoveTo(EntryOf(section));
}

void AnimationCompositionPlayState::PreviewAll() noexcept {
    isAll_ = true;
    waiting_.Reset();
    if (HasContent()) {
        ChoosePath(0, AnimationCompositionNoSection);
        MoveTo(isPlaying_ && !MovesForward() ? path_.End() : path_.Start());
    }
}

void AnimationCompositionPlayState::Play(AnimationPreviewDirection direction) noexcept {
    direction_ = direction;
    if (!CanMove()) {
        return;
    }

    const bool isForward = MovesForward();
    if (!isPlaying_ && HasContent() && path_.IsAtEnd(place_, isForward)) {
        MoveTo(isForward ? path_.Start() : path_.End());
    }

    isPlaying_ = true;
}

void AnimationCompositionPlayState::SetLooping(bool isLooping) noexcept {
    if (isLooping_ == isLooping) {
        return;
    }

    isLooping_ = isLooping;
    if (HasContent()) {
        ChoosePath(place_.section, Head());
        needsStart_ = true;
    }
}

Result<void> AnimationCompositionPlayState::SetSpeed(double speed) noexcept {
    if (!math::IsFinite(speed) || speed <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    speed_ = speed;
    return Result<void>::Success();
}

double AnimationCompositionPlayState::AdvanceSeconds(double realSeconds) const noexcept {
    const bool isValid = math::IsFinite(realSeconds) && realSeconds > 0.0;
    return isValid ? math::Min(realSeconds, AnimationPreviewClock::MaxFrameSeconds) * speed_ : 0.0;
}

uint32 AnimationCompositionPlayState::FindNumber(uint32 number) const noexcept {
    if (number == AnimationCompositionNoSection) {
        return AnimationCompositionNoSection;
    }

    for (uint32 section = 0; section < numbers_.Size(); ++section) {
        if (numbers_[section] == number) {
            return section;
        }
    }

    return AnimationCompositionNoSection;
}

uint32 AnimationCompositionPlayState::SectionAt(float seconds) const noexcept {
    uint32 found = 0;
    for (uint32 section = 1; section < sections_.Size(); ++section) {
        if (sections_[section].start <= seconds) {
            found = section;
        }
    }

    return found;
}

void AnimationCompositionPlayState::ChoosePath(uint32 section, uint32 head) noexcept {
    AnimationCompositionPreviewPath path(sections_.GetAllocator());
    // 메모리가 없으면 보던 길이 남는다. 그러면 section은 어디로도 이어지지 않는다.
    if (BuildPath(path, section, head)) {
        path_ = Move(path);
    }
}

Result<void> AnimationCompositionPlayState::BuildPath(AnimationCompositionPreviewPath& out,
                                                      uint32 section, uint32 head) const noexcept {
    if (isAll_) {
        Array<uint32> order(sections_.GetAllocator());
        if (auto reserved = order.TryReserve(sections_.Size()); !reserved) {
            return reserved;
        }

        for (uint32 each = 0; each < sections_.Size(); ++each) {
            (void)order.TryPushBack(each);
        }

        return out.Build(sections_.View(), order.View(),
                         isLooping_ ? 0 : AnimationCompositionNoSection);
    }

    uint32 chain = chains_.FindHead(head);
    if (chain == AnimationCompositionChains::NoChain || !chains_.Contains(chain, section)) {
        chain = chains_.FindFirst(section);
    }

    const Span<const uint32> order = chains_.Sections(chain);
    const uint32 own = chains_.LoopsTo(chain);
    const uint32 loopsTo = own == AnimationCompositionNoSection && isLooping_ ? order[0] : own;
    return out.Build(sections_.View(), order, loopsTo);
}

void AnimationCompositionPlayState::MoveTo(const AnimationCompositionPlace& place) noexcept {
    place_ = place;
    waiting_.Reset();
    needsStart_ = true;
}

AnimationCompositionPlace AnimationCompositionPlayState::EntryOf(uint32 section) const noexcept {
    const bool entersAtEnd = isPlaying_ && !MovesForward();
    const AnimationCompositionTimelineSection& found = sections_[section];
    return {.section = section, .time = entersAtEnd ? found.end : found.start};
}

uint32 AnimationCompositionPlayState::Head() const noexcept {
    return path_.IsEmpty() ? AnimationCompositionNoSection : path_.Steps()[0];
}

} // namespace rocks::editor
