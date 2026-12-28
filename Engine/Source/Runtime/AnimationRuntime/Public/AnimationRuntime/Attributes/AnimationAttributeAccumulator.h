#pragma once

#include <Animation/AnimationAttributeBlendMode.h>
#include <AnimationRuntime/Attributes/AnimationAttributeValue.h>

namespace rocks {

// 여러 pose에서 속성 하나의 값을 정한다(Docs/Design/AnimationRuntime 10.3절). 섞는 규칙은 여기에만
// 있다. 대개 AnimationAttributeBlender나 AnimationAttributeBlend.h의 함수로 쓴다.
//
// 사용 예:
//   AnimationAttributeAccumulator blended;
//   blended.Add(first, AnimationAttributeBlendMode::Blend, 0.25);
//   blended.Add(second, AnimationAttributeBlendMode::Blend, 0.75);
//   const AnimationAttributeValue value = blended.Finish(1.0);
class ROCKS_ANIMATIONRUNTIME_API AnimationAttributeAccumulator {
public:
    // 이 속성을 가진 pose 하나를 더한다. 가중이 1e-5 이하면 갖지 않은 것으로 보고 더하지 않는다.
    // 타입은 처음 더한 것과 같아야 한다(ROCKS_ASSERT). 방식은 처음 더한 것을 쓴다.
    void Add(const AnimationAttributeValue& value, AnimationAttributeBlendMode mode,
             double weight) noexcept;

    // 더한 pose가 없는지다. 그러면 결과에도 이 속성이 없다.
    bool IsEmpty() const noexcept {
        return count_ == 0;
    }

    AnimationAttributeBlendMode Mode() const noexcept {
        return mode_;
    }

    // 결과다. total은 이 속성이 없는 pose까지 모든 pose의 가중의 합이다. 1e-5 이하인 가중은
    // total에도 넣지 않는다. 모자란 만큼은 맨 뒤에 기본값을 더한 것으로 본다. 계약: IsEmpty()가
    // 아니다(ROCKS_ASSERT).
    AnimationAttributeValue Finish(double total) const noexcept;

private:
    // 가장 큰 타입인 변환의 수다(이동 3, 회전 4, 크기 3).
    static constexpr usize MaxNumbers = 10;

    double sums_[MaxNumbers] = {};
    double weight_ = 0.0;
    double topWeight_ = 0.0;
    // 가중이 가장 큰 pose의 값이다. 같으면 앞의 것이다.
    AnimationAttributeValue top_;
    uint32 count_ = 0;
    AnimationAttributeBlendMode mode_ = AnimationAttributeBlendMode::Blend;
};

} // namespace rocks
