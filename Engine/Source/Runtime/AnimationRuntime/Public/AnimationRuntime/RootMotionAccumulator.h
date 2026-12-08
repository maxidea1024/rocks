#pragma once

#include <Core/Math/Transform.h>

namespace rocks {

// root motion 조각을 합친다(Docs/Design/AnimationRuntime 6.3절·7.8절, UE
// FRootMotionMovementParams). 차례 합성(Accumulate)과 가중 합(AccumulateWithBlend →
// MakeUpToFullWeight)을 모두 한다.
//
// 사용 예(섞기 공간 표본 둘을 가중으로 모은 뒤 모자란 가중을 항등으로 채운다):
//   // pieceA·pieceB = ExtractRootMotion(binding, playback, context, delta, loop)
//   RootMotionAccumulator motion;
//   motion.AccumulateWithBlend(pieceA, 0.3f);
//   motion.AccumulateWithBlend(pieceB, 0.7f);
//   motion.MakeUpToFullWeight();
//   const Transform3f moved = motion.Transform();
//
// 스레드: 동기화하지 않는 값이다.
class ROCKS_ANIMATIONRUNTIME_API RootMotionAccumulator {
public:
    // 조각을 하나라도 받았으면 참이다.
    bool HasRootMotion() const noexcept {
        return hasRootMotion_;
    }

    // 누적 변환이다(조각이 없으면 항등). scale은 늘 1이다. 가중 합 도중의 회전은 정규화하지 않은
    // 성분 합이므로 MakeUpToFullWeight 뒤에 읽는다.
    const Transform3f& Transform() const noexcept {
        return transform_;
    }

    // 받은 가중의 합이다(UE BlendWeight). 첫 Accumulate는 1이고, 이어지는 Accumulate는 바꾸지
    // 않는다.
    float BlendWeight() const noexcept {
        return blendWeight_;
    }

    // 조각 piece를 더한다: 처음이면 piece(가중 1), 아니면 piece를 먼저·이전 누적을 나중에 합성한다
    // (UE InTransform * RootMotionTransform). 매번 scale을 1로 둔다(UE RootMotionScale).
    void Accumulate(const Transform3f& piece) noexcept;

    // other에 조각이 있으면 Accumulate(other.Transform())이다.
    void Accumulate(const RootMotionAccumulator& other) noexcept;

    // 가중 weight로 piece를 더한다(UE AccumulateWithBlend). 처음이면 누적 = piece · weight(회전 네
    // 성분·이동에 곱한다 — 정규화하지 않는다), 이어지면 회전에 최단 경로 부호로 piece.rotation ·
    // weight를, 이동에 piece.translation · weight를 더한다. 가중 합에 weight를 더한다.
    void AccumulateWithBlend(const Transform3f& piece, float weight) noexcept;

    // other에 조각이 있으면 AccumulateWithBlend(other.Transform(), weight)이다.
    void AccumulateWithBlend(const RootMotionAccumulator& other, float weight) noexcept;

    // 가중 합이 1보다 모자라면(남은 가중 > 1e-4) 항등을 남은 가중으로 더하고 회전을 정규화한다(UE
    // MakeUpToFullWeight — 길이가 0에 가까운 회전은 항등). 조각이 없어도 항등이 들어간다(UE와
    // 같다 — 조건은 부르는 쪽이 본다).
    void MakeUpToFullWeight() noexcept;

    // 회전만 정규화한다(UE FTransform::NormalizeRotation — 길이가 0에 가까우면 항등). 가중 합을
    // 채우지 않고 넘길 때 쓴다(UE AnimInstance가 proxy root motion을 넘기는 경로).
    void NormalizeRotation() noexcept;

    // 누적의 alpha 몫(회전 Slerp(항등, 회전, alpha), 이동 · alpha)을 꺼내 돌려주고 나머지를
    // 남긴다(UE ConsumeRootMotion). 돌려주는 값은 그 몫 하나를 받은 누적기다(가중 1). 계약: 회전이
    // 정규화돼 있다(ROCKS_ASSERT — MakeUpToFullWeight나 Accumulate만 쓴 뒤).
    RootMotionAccumulator Consume(float alpha) noexcept;

    // 누적 이동에 scale을 곱한다(UE ScaleRootMotionTranslation).
    void ScaleTranslation(float scale) noexcept;

    // 조각이 없는 상태로 되돌린다(가중 0).
    void Reset() noexcept;

private:
    Transform3f transform_ = Transform3f::Identity();
    float blendWeight_ = 0.0f;
    bool hasRootMotion_ = false;
};

} // namespace rocks
