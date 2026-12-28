#include "AnimationCompositionPreviewPath.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace animation_composition_preview_path {

constexpr uint32 None = AnimationCompositionNoSection;

// 눈금과 이만큼(한 프레임의 비율) 가까우면 같은 자리다. 시간이 float이라 눈금에 꼭 맞지 않는다.
constexpr double FrameTolerance = 1.0e-3;

// 시각 seconds에서 눈금을 견줄 때의 허용 오차(프레임)다. 긴 컴포지션에서는 float의 간격이 위의
// 비율보다 크다. 그대로 두면 같은 시간을 돌려줘 한 프레임 단추가 그 자리에 멈춘다.
double ToleranceAt(float seconds, double frameRate) noexcept {
    // float의 간격은 값의 2^-23배를 넘지 않는다.
    constexpr double FloatSpacing = 1.0 / 8388608.0;
    return math::Max(FrameTolerance,
                     math::Abs(static_cast<double>(seconds)) * FloatSpacing * frameRate);
}

} // namespace animation_composition_preview_path

Result<void>
AnimationCompositionPreviewPath::Build(Span<const AnimationCompositionTimelineSection> sections,
                                       Span<const uint32> order, uint32 loopsTo) noexcept {
    using namespace animation_composition_preview_path;
    if (order.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = steps_.GetAllocator();
    Array<uint32> steps(allocator);
    Array<Section> built(allocator);
    if (auto copied = steps.TryAppend(order); !copied) {
        return copied;
    }

    if (auto sized = built.TryResize(sections.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < sections.Size(); ++index) {
        built[index].start = sections[index].start;
        built[index].end = sections[index].end;
    }

    for (usize step = 0; step < order.Size(); ++step) {
        const uint32 section = order[step];
        if (section >= built.Size() || built[section].step != None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        built[section].step = static_cast<uint32>(step);
        if (step > 0) {
            built[order[step - 1]].next = section;
            built[section].previous = order[step - 1];
        }
    }

    if (loopsTo != None) {
        if (loopsTo >= built.Size() || built[loopsTo].step == None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const uint32 last = order[order.Size() - 1];
        built[last].next = loopsTo;
        Section& target = built[loopsTo];
        target.previous = target.previous == None ? last : math::Max(target.previous, last);
    }

    steps_ = Move(steps);
    sections_ = Move(built);
    return Result<void>::Success();
}

void AnimationCompositionPreviewPath::Clear() noexcept {
    steps_.Clear();
    sections_.Clear();
}

uint32 AnimationCompositionPreviewPath::StepOf(uint32 section) const noexcept {
    return section < sections_.Size() ? sections_[section].step : AnimationCompositionNoSection;
}

uint32 AnimationCompositionPreviewPath::Next(uint32 section) const noexcept {
    return section < sections_.Size() ? sections_[section].next : AnimationCompositionNoSection;
}

uint32 AnimationCompositionPreviewPath::Previous(uint32 section) const noexcept {
    return section < sections_.Size() ? sections_[section].previous : AnimationCompositionNoSection;
}

AnimationCompositionPlace AnimationCompositionPreviewPath::Start() const noexcept {
    return {.section = steps_[0], .time = sections_[steps_[0]].start};
}

AnimationCompositionPlace AnimationCompositionPreviewPath::End() const noexcept {
    return {.section = steps_.Last(), .time = sections_[steps_.Last()].end};
}

bool AnimationCompositionPreviewPath::IsAtEnd(const AnimationCompositionPlace& place,
                                              bool isForward) const noexcept {
    if (!Contains(place.section)) {
        return false;
    }

    const Section& section = sections_[place.section];
    return isForward
               ? section.next == AnimationCompositionNoSection && place.time >= section.end
               : section.previous == AnimationCompositionNoSection && place.time <= section.start;
}

AnimationCompositionPlace
AnimationCompositionPreviewPath::Step(const AnimationCompositionPlace& from, int32 frames,
                                      double frameRate) const noexcept {
    if (!math::IsFinite(frameRate) || frameRate <= 0.0 || !Contains(from.section)) {
        return from;
    }

    AnimationCompositionPlace place = from;
    for (; frames > 0; --frames) {
        place = StepForward(place, frameRate);
    }

    for (; frames < 0; ++frames) {
        place = StepBackward(place, frameRate);
    }

    return place;
}

AnimationCompositionPlace
AnimationCompositionPreviewPath::StepForward(const AnimationCompositionPlace& from,
                                             double frameRate) const noexcept {
    using namespace animation_composition_preview_path;
    const Section& section = sections_[from.section];
    const double end = static_cast<double>(section.end) * frameRate;
    const double tolerance = ToleranceAt(section.end, frameRate);
    const double frame = math::Floor(static_cast<double>(from.time) * frameRate + tolerance) + 1.0;
    if (frame < end - tolerance) {
        return {.section = from.section, .time = static_cast<float>(frame / frameRate)};
    }

    // 이어지는 섹션의 끝은 다음 섹션의 시작이라 보이지 않는다. 길의 마지막 끝에만 선다.
    const bool isLast = from.section == steps_.Last();
    if (section.next == None || (isLast && from.time < section.end)) {
        return {.section = from.section, .time = section.end};
    }

    return {.section = section.next, .time = sections_[section.next].start};
}

AnimationCompositionPlace
AnimationCompositionPreviewPath::StepBackward(const AnimationCompositionPlace& from,
                                              double frameRate) const noexcept {
    using namespace animation_composition_preview_path;
    const Section& section = sections_[from.section];
    if (from.time > section.start) {
        return LastBefore(from.section, from.time, frameRate);
    }

    return section.previous == None
               ? AnimationCompositionPlace{.section = from.section, .time = section.start}
               : LastBefore(section.previous, sections_[section.previous].end, frameRate);
}

AnimationCompositionPlace
AnimationCompositionPreviewPath::LastBefore(uint32 section, float time,
                                            double frameRate) const noexcept {
    using namespace animation_composition_preview_path;
    const double tolerance = ToleranceAt(time, frameRate);
    const double frame = math::Ceil(static_cast<double>(time) * frameRate - tolerance) - 1.0;
    // 시작이 눈금에 꼭 맞으면 둘 가운데 시작이다.
    const float start = sections_[section].start;
    const double first = static_cast<double>(start) * frameRate + tolerance;
    return {.section = section,
            .time = frame <= first ? start : static_cast<float>(frame / frameRate)};
}

} // namespace rocks::editor
