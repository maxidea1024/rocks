#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

// additive pose 만들기·적용이다(Docs/Design/AnimationRuntime 7.3·7.4절, UE FAnimationRuntime::
// ConvertPoseToAdditive·ConvertPoseToMeshRotation·ConvertMeshRotationPoseToLocalSpace·
// AccumulateAdditivePose).
//
// 공통 계약: bones(오름차순·부모 포함)의 칸만 읽고 쓴다. 버퍼 길이는 같다(ROCKS_ASSERT). 할당하지
// 않는다.
namespace rocks {

class PoseSkeleton;

// bones를 움직임이 없는 additive로 쓴다(회전 항등, 이동 0, scale 0 — UE ResetToAdditiveIdentity).
// 더해도 자세가 바뀌지 않고, 두 공간의 결과가 같다.
ROCKS_ANIMATIONRUNTIME_API void ResetToAdditiveIdentity(Span<const uint16> bones,
                                                        Span<Transform3f> local) noexcept;

// target을 base에 대한 additive로 바꾼다: 회전 = target × base⁻¹, 이동 = target − base, scale =
// target · SafeReciprocal(base) − 1(1e-8 이하 성분의 역수는 0), 회전 정규화(UE
// ConvertTransformToAdditive).
ROCKS_ANIMATIONRUNTIME_API void ConvertToAdditive(Span<Transform3f> target,
                                                  Span<const Transform3f> base,
                                                  Span<const uint16> bones) noexcept;

// local 회전을 mesh 공간 회전으로 바꾼다(오름차순, 루트 제외 — 회전 = 부모 × 본). 정규화하지 않고
// 이동·scale은 그대로다.
ROCKS_ANIMATIONRUNTIME_API void ConvertToMeshRotation(const PoseSkeleton& skeleton,
                                                      Span<Transform3f> local,
                                                      Span<const uint16> bones) noexcept;

// mesh 공간 회전을 local 회전으로 되돌린다(내림차순, 루트 제외 — 회전 = 부모⁻¹ × 본). 정규화하지
// 않는다.
ROCKS_ANIMATIONRUNTIME_API void ConvertMeshRotationToLocal(const PoseSkeleton& skeleton,
                                                           Span<Transform3f> pose,
                                                           Span<const uint16> bones) noexcept;

// base에 additive를 weight만큼 더한다(UE AccumulateAdditivePose). weight가 의미 있으면(> 1e-5)
// LocalSpace는 local에서, MeshSpaceRotation은 base를 mesh 회전으로 바꿔 더한 뒤 되돌린다. 전체
// 가중이면 회전 = (additive · w) × 회전, 아니면 항등에서 additive로 w만큼 섞은 회전을 곱한다.
// 이동은 더하고 scale은 1 + additive · w를 곱한다. 끝에 회전을 정규화한다(weight와 상관없이).
//
// 사용 예(조준 offset 위에):
//   AccumulateAdditive(bones, pose.Local(), aimOffset.Local(), 0.7f, AdditiveType::LocalSpace,
//                      required.Evaluate());
//
// 계약: type은 None이 아니다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API void AccumulateAdditive(const PoseSkeleton& skeleton,
                                                   Span<Transform3f> base,
                                                   Span<const Transform3f> additive, float weight,
                                                   AdditiveType type,
                                                   Span<const uint16> bones) noexcept;

// AccumulateAdditive와 같지만 가중이 본마다 다르다(UE SlotEvaluatePoseWithBlendProfiles의 가산
// 부분).
//
// 계약: type은 None이 아니고 weights의 길이는 본 수다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API void
AccumulateAdditiveByBone(const PoseSkeleton& skeleton, Span<Transform3f> base,
                         Span<const Transform3f> additive, Span<const float> weights,
                         AdditiveType type, Span<const uint16> bones) noexcept;

} // namespace rocks
