#pragma once

#include "../Private/Composition/Preview/AnimationCompositionPlace.h"

#include <AnimationRuntime/Composition/AnimationCompositionTimelineSection.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>

// 컴포지션 미리 보기의 길과 상태를 시험할 섹션들이다. 이름은 두지 않는다.
namespace rocks::editor::composition_play_test {

inline constexpr uint32 None = AnimationCompositionNoSection;

// 놓인 순서의 섹션 Count개다.
template <usize Count>
struct TestSections {
    AnimationCompositionTimelineSection values[Count]{};

    // 1초씩이고 연결이 next다.
    explicit TestSections(const uint32 (&next)[Count]) noexcept {
        for (usize index = 0; index < Count; ++index) {
            values[index].start = static_cast<float>(index);
            values[index].end = static_cast<float>(index + 1);
            values[index].next = next[index];
        }
    }

    // 섹션이 만나는 시간들이다. 연결은 없다.
    explicit TestSections(const float (&bounds)[Count + 1]) noexcept {
        for (usize index = 0; index < Count; ++index) {
            values[index].start = bounds[index];
            values[index].end = bounds[index + 1];
        }
    }

    Span<const AnimationCompositionTimelineSection> View() const noexcept {
        return {values, Count};
    }
};

template <usize Count>
bool IsSamePlay(Span<const uint32> found, const uint32 (&expected)[Count]) noexcept {
    if (found.Size() != Count) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        if (found[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

inline bool IsAt(const AnimationCompositionPlace& place, uint32 section, float time) noexcept {
    constexpr float Tolerance = 1.0e-5f;
    return place.section == section && math::Abs(place.time - time) <= Tolerance;
}

} // namespace rocks::editor::composition_play_test
