#pragma once

#include <Core/Math/Transform.h>

namespace rocks {

// root motion 조각을 차례로 합친다(Docs/Design/AnimationRuntime 6.3절, UE
// FRootMotionMovementParams의 Set·Accumulate·GetRootMotionTransform). 가중 누적은 섞기(AR4)와 함께
// 더한다.
//
// 사용 예:
//   RootMotionAccumulator motion;
//   motion.Accumulate(ExtractRootMotion(binding, playback, context, delta, clip.loop));
//   const Transform3f moved = motion.Transform();
//
// 스레드: 동기화하지 않는 값이다.
class RootMotionAccumulator {
public:
    // 조각을 하나라도 받았으면 참이다.
    bool HasRootMotion() const noexcept {
        return hasRootMotion_;
    }

    // 누적 변환이다(조각이 없으면 항등). scale은 늘 1이다.
    const Transform3f& Transform() const noexcept {
        return transform_;
    }

    // 조각 piece를 더한다: 처음이면 piece, 아니면 piece를 먼저·이전 누적을 나중에 합성한다(UE
    // InTransform * RootMotionTransform). 매번 scale을 1로 둔다(UE RootMotionScale).
    void Accumulate(const Transform3f& piece) noexcept {
        transform_ = hasRootMotion_ ? Transform3f::MultiplyDiscardShear(piece, transform_) : piece;
        transform_.scale = Vec3::One();
        hasRootMotion_ = true;
    }

    // 조각이 없는 상태로 되돌린다.
    void Reset() noexcept {
        transform_ = Transform3f::Identity();
        hasRootMotion_ = false;
    }

private:
    Transform3f transform_ = Transform3f::Identity();
    bool hasRootMotion_ = false;
};

} // namespace rocks
