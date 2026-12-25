#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionStart.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimeline.h>

namespace rocks::animation_composition_detail {

// 시작점에서 섹션을 하나씩 따라가는 계산이다(Docs/Design/AnimationComposition 5.1절). 위치, 시간
// 범위, 끝나는 시간이 모두 이것을 써서 섹션을 떠나는 시간이 정확히 같다.
//
// 섹션마다 시작점부터 움직인 거리를 갖고, 시간은 거리 ÷ |배율|이다. 시간 늘이기가 있으면 거리는
// 고른 위치에서 잰다(5.5절). 섹션 수만큼 걸으면 반드시 반복 안이다. 거기서부터는 거리를 "반복에
// 들어간 거리 + 한 바퀴 × 바퀴 수 + 바퀴 안 거리"로 구하므로 한 바퀴씩 걸은 결과와 건너뛴 결과가
// 같다.
//
// 계약: start.rate는 0이 아니다. timeline은 이 객체보다 오래 산다.
class AnimationCompositionWalk {
public:
    AnimationCompositionWalk(const AnimationCompositionTimeline& timeline,
                             const AnimationCompositionStart& start) noexcept;

    uint32 Section() const noexcept {
        return section_;
    }

    // 지금 섹션에 들어온 시간과 떠나는 시간(초)이다.
    double BeginTime() const noexcept {
        return beginDistance_ / speed_;
    }

    double EndTime() const noexcept {
        return endDistance_ / speed_;
    }

    // 지금 섹션에 들어온 위치다. 시작점의 섹션이면 시작 위치다.
    float BeginPosition() const noexcept {
        return beginPosition_;
    }

    // 지금 섹션을 떠나는 위치다(역재생이면 섹션의 시작).
    float EndPosition() const noexcept;

    // 지금 섹션 안에서 elapsed의 위치다. 섹션을 넘지 않는다.
    float PositionAt(double elapsed) const noexcept;

    // 이어질 섹션으로 간다. 없으면 그대로 두고 거짓이다.
    bool Step() noexcept;

    // elapsed에 있는 섹션까지 간다. 그 전에 끝에 닿았으면 마지막 섹션에 머물고 거짓이다.
    bool Seek(double elapsed) noexcept;

private:
    uint32 NextSection(uint32 section) const noexcept;
    float EntryPosition(uint32 section) const noexcept;
    // 고른 위치에서 잰 길이다.
    double SectionLength(uint32 section) const noexcept;
    double Even(float position) const noexcept;
    void EnterLoop() noexcept;
    // 반복 안에서 지금 섹션의 거리 둘을 다시 구한다.
    void UpdateLoopDistances() noexcept;
    // 반복의 첫 섹션에서 elapsed가 있는 바퀴로 건너뛴다.
    void SkipLaps(double elapsed) noexcept;

    const AnimationCompositionTimeline& timeline_;
    const AnimationCompositionStretch* stretch_ = nullptr;
    double speed_ = 0.0;
    bool forward_ = true;
    uint32 section_ = 0;
    float beginPosition_ = 0.0f;
    // beginPosition_의 고른 위치다.
    double beginEven_ = 0.0;
    double beginDistance_ = 0.0;
    double endDistance_ = 0.0;
    uint32 steps_ = 0;

    bool looping_ = false;
    uint32 loopHead_ = 0;
    double loopDistance_ = 0.0;
    double lapLength_ = 0.0;
    double lap_ = 0.0;
    double lapOffset_ = 0.0;
};

} // namespace rocks::animation_composition_detail
