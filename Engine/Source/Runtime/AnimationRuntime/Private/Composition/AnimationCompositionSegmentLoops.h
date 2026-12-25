#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionPlacedSegment.h>

namespace rocks::animation_composition_detail {

// 세그먼트의 반복 하나하나가 타임라인에서 차지하는 구간과, 그 안에서 타임라인 위치와 클립 시간을
// 서로 바꾸는 계산이다(Docs/Design/AnimationComposition 4.2절).
//
// 반복의 끝은 다음 반복의 시작과, 마지막 반복의 끝은 다음 세그먼트의 시작과 정확히 같다.
//
// 계약: segment는 재생 자료의 것이고(길이 > 0, 배율 ≠ 0) 이 객체보다 오래 산다.
class AnimationCompositionSegmentLoops {
public:
    explicit AnimationCompositionSegmentLoops(
        const AnimationCompositionPlacedSegment& segment) noexcept
        : segment_(segment), loopTime_(segment.length / static_cast<double>(segment.loopCount)) {
    }

    // 반복의 타임라인 시작과 끝(초)이다. loop는 loopCount 미만이다.
    double Start(uint32 loop) const noexcept;
    double End(uint32 loop) const noexcept;

    // position이 놓인 반복이다. 나눗셈의 반올림 때문에 경계 근처에서는 하나 앞이나 뒤일 수 있다.
    // 세그먼트 밖이면 가까운 쪽 끝의 반복이다.
    uint32 Near(double position) const noexcept;

    // [low, high]에 걸친 반복을 모두 포함하는 첫 반복과 마지막 반복이다. 양 끝에는 걸치지 않는
    // 반복이 하나씩 더 있을 수 있다.
    uint32 First(double low) const noexcept;
    uint32 Last(double high) const noexcept;

    // 반복 안의 타임라인 위치에 재생되는 클립 시간이다. 쓰는 범위를 넘지 않는다.
    double ClipTime(uint32 loop, double position) const noexcept;

    // 반복 안에서 clipTime이 재생되는 타임라인 위치다. 쓰는 범위의 양 끝은 반복의 양 끝과 정확히
    // 같고, 범위 밖의 시간은 그대로 늘려서 구한다.
    double Position(uint32 loop, double clipTime) const noexcept;

private:
    // 정방향으로 재생할 때 반복이 시작하는 클립 시간과 끝나는 클립 시간이다.
    double EntryTime() const noexcept;
    double ExitTime() const noexcept;

    const AnimationCompositionPlacedSegment& segment_;
    double loopTime_ = 0.0;
};

} // namespace rocks::animation_composition_detail
