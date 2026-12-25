#include "AnimationCompositionWalk.h"

#include <AnimationRuntime/Composition/AnimationCompositionStretch.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks::animation_composition_detail {

AnimationCompositionWalk::AnimationCompositionWalk(const AnimationCompositionTimeline& timeline,
                                                   const AnimationCompositionStart& start) noexcept
    : timeline_(timeline), stretch_(start.stretch),
      speed_(math::Abs(static_cast<double>(start.rate))), forward_(start.rate > 0.0f),
      section_(start.section), beginPosition_(start.position) {
    ROCKS_ASSERT(speed_ > 0.0);
    beginEven_ = Even(beginPosition_);
    endDistance_ = math::Abs(Even(EndPosition()) - beginEven_);
}

float AnimationCompositionWalk::EndPosition() const noexcept {
    const AnimationCompositionTimelineSection& section = timeline_.Section(section_);
    return forward_ ? section.end : section.start;
}

float AnimationCompositionWalk::PositionAt(double elapsed) const noexcept {
    if (elapsed >= EndTime()) {
        return EndPosition();
    }

    const double moved = math::Max((elapsed - BeginTime()) * speed_, 0.0);
    const double even = forward_ ? beginEven_ + moved : beginEven_ - moved;
    const float position =
        static_cast<float>(stretch_ != nullptr ? stretch_->ToPosition(even) : even);
    // 되돌린 위치는 반올림 때문에 들어온 위치보다 앞설 수 있다.
    return forward_ ? math::Clamp(position, beginPosition_, EndPosition())
                    : math::Clamp(position, EndPosition(), beginPosition_);
}

uint32 AnimationCompositionWalk::NextSection(uint32 section) const noexcept {
    const AnimationCompositionTimelineSection& value = timeline_.Section(section);
    return forward_ ? value.next : value.previous;
}

float AnimationCompositionWalk::EntryPosition(uint32 section) const noexcept {
    const AnimationCompositionTimelineSection& value = timeline_.Section(section);
    return forward_ ? value.start : value.end;
}

double AnimationCompositionWalk::SectionLength(uint32 section) const noexcept {
    const AnimationCompositionTimelineSection& value = timeline_.Section(section);
    return Even(value.end) - Even(value.start);
}

double AnimationCompositionWalk::Even(float position) const noexcept {
    const double exact = static_cast<double>(position);
    return stretch_ != nullptr ? stretch_->ToEven(exact) : exact;
}

bool AnimationCompositionWalk::Step() noexcept {
    const uint32 next = NextSection(section_);
    if (next == AnimationCompositionNoSection) {
        return false;
    }

    if (looping_) {
        if (next == loopHead_) {
            lap_ += 1.0;
            lapOffset_ = 0.0;
        } else {
            lapOffset_ += SectionLength(section_);
        }
    }

    section_ = next;
    beginPosition_ = EntryPosition(next);
    beginEven_ = Even(beginPosition_);
    if (looping_) {
        UpdateLoopDistances();
        return true;
    }

    beginDistance_ = endDistance_;
    endDistance_ = beginDistance_ + SectionLength(next);
    ++steps_;
    // 섹션 수만큼 걸었으면 이미 지난 섹션을 반드시 다시 만났으므로 지금 섹션은 반복 안이다.
    if (steps_ == timeline_.SectionCount()) {
        EnterLoop();
    }

    return true;
}

void AnimationCompositionWalk::EnterLoop() noexcept {
    looping_ = true;
    loopHead_ = section_;
    loopDistance_ = beginDistance_;
    lapLength_ = 0.0;
    uint32 section = loopHead_;
    do {
        lapLength_ += SectionLength(section);
        section = NextSection(section);
    } while (section != loopHead_);

    UpdateLoopDistances();
}

void AnimationCompositionWalk::UpdateLoopDistances() noexcept {
    const double lapDistance = loopDistance_ + lap_ * lapLength_;
    beginDistance_ = lapDistance + lapOffset_;
    // 바퀴의 끝은 다음 바퀴의 시작과 같은 식으로 구한다.
    endDistance_ = NextSection(section_) == loopHead_
                       ? loopDistance_ + (lap_ + 1.0) * lapLength_
                       : lapDistance + (lapOffset_ + SectionLength(section_));
}

void AnimationCompositionWalk::SkipLaps(double elapsed) noexcept {
    const auto lapTime = [this](double lap) noexcept {
        return (loopDistance_ + lap * lapLength_) / speed_;
    };
    double lap = math::Floor((elapsed * speed_ - loopDistance_) / lapLength_);
    // 나눗셈의 반올림이 바퀴 경계를 넘었으면 시간 비교에 맞춘다.
    if (lapTime(lap) > elapsed) {
        lap -= 1.0;
    } else if (lapTime(lap + 1.0) <= elapsed) {
        lap += 1.0;
    }

    if (lap > lap_) {
        lap_ = lap;
        UpdateLoopDistances();
    }
}

bool AnimationCompositionWalk::Seek(double elapsed) noexcept {
    bool skipped = false;
    // 반복 전 섹션과 마지막 바퀴를 걷는다. 경과 시간이 아주 커서 바퀴 수가 double에서 늘지 않아도
    // 끝난다.
    const uint32 maxSteps = timeline_.SectionCount() * 2;
    for (uint32 step = 0; step <= maxSteps; ++step) {
        if (looping_ && !skipped) {
            SkipLaps(elapsed);
            skipped = true;
        }

        if (elapsed < EndTime()) {
            return true;
        }

        if (!Step()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::animation_composition_detail
