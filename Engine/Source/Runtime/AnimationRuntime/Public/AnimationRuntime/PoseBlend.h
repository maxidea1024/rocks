#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

// pose 가중 섞기다(Docs/Design/AnimationRuntime 7.2절, UE FAnimationRuntime::BlendPosesTogether·
// BlendTwoPosesTogether·BlendTwoPosesTogetherPerBone).
//
// 공통 계약: 함수는 bones(보통 RequiredBones::Evaluate())의 칸만 읽고 쓴다. 모든 pose 버퍼 길이는
// 같다(ROCKS_ASSERT). 가중치는 정규화하지 않는다(합이 1이 되게 하는 것은 부르는 쪽이다). 할당하지
// 않는다.
namespace rocks {

// 본마다 out = Σ poses[i] · weights[i]이다(회전은 첫 pose와 같은 반구로 맞춰 더한다 — UE 최단 경로
// 누적). pose가 둘 이상이면 끝에 회전을 정규화한다(하나면 정규화하지 않는다 — UE와 같다).
//
// 계약: poses는 비어 있지 않고 weights와 길이가 같다(ROCKS_ASSERT). out은 poses[0]과만 같은
// 버퍼여도 된다.
ROCKS_ANIMATIONRUNTIME_API void BlendPoses(Span<const Span<const Transform3f>> poses,
                                           Span<const float> weights, Span<const uint16> bones,
                                           Span<Transform3f> out) noexcept;

// BlendPoses와 같지만 가중이 본마다 다르다: 본마다 out = Σ poses[i][bone] · weights[i][bone]이다(UE
// SlotEvaluatePoseWithBlendProfiles). pose가 하나여도 끝에 회전을 정규화한다(UE와 같다).
//
// 계약: poses는 비어 있지 않고 weights와 길이가 같다. weights[i]의 길이는 본 수다(ROCKS_ASSERT).
// out은 poses[0]과만 같은 버퍼여도 된다.
ROCKS_ANIMATIONRUNTIME_API void BlendPosesByBone(Span<const Span<const Transform3f>> poses,
                                                 Span<const Span<const float>> weights,
                                                 Span<const uint16> bones,
                                                 Span<Transform3f> out) noexcept;

// out = first · weightOfFirst + second · (1 − weightOfFirst), 회전 정규화다. out은 first와 같은
// 버퍼여도 된다.
//
// 사용 예(전환 섞기):
//   BlendTwoPoses(from.Local(), to.Local(), 1.0f - alpha, required.Evaluate(), from.Local());
ROCKS_ANIMATIONRUNTIME_API void BlendTwoPoses(Span<const Transform3f> first,
                                              Span<const Transform3f> second, float weightOfFirst,
                                              Span<const uint16> bones,
                                              Span<Transform3f> out) noexcept;

// 본별 가중 섞기다. weightsOfSecond[bone](본 수 길이)이 전체(≥ 1 − 1e-5)면 second, 의미 있으면(>
// 1e-5) 두 pose의 가중 섞기, 아니면 first다. 끝에 회전을 정규화한다. out은 first와 같은 버퍼여도
// 된다.
ROCKS_ANIMATIONRUNTIME_API void BlendTwoPosesPerBone(Span<const Transform3f> first,
                                                     Span<const Transform3f> second,
                                                     Span<const float> weightsOfSecond,
                                                     Span<const uint16> bones,
                                                     Span<Transform3f> out) noexcept;

// bones의 회전을 정규화한다(UE FCompactPose::NormalizeRotations). 길이가 0에 가까운 회전은 항등이
// 된다. 여러 단계로 섞은 자세를 내보내기 전에 한 번 부른다.
ROCKS_ANIMATIONRUNTIME_API void NormalizePoseRotations(Span<const uint16> bones,
                                                       Span<Transform3f> pose) noexcept;

} // namespace rocks
