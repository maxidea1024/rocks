#pragma once

#include <AnimationRuntime/BoneMaskWeight.h>
#include <AnimationRuntime/PerBoneBlendFlags.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class PerBoneBlendScratch;
class PoseSkeleton;

// base 위에 blendPoses를 본별 마스크 가중으로 섞어 out에 쓴다(Docs/Design/AnimationRuntime 7.9.4절,
// UE FAnimationRuntime::BlendPosesPerBoneFilter의 pose 부분). bones 오름차순(부모 먼저)으로 본마다
// weights[b]의 pose를 clamp(weight, 0, 1)로 섞는다. flags가 mesh·root 공간이면 회전·scale을 그
// 공간에서 섞어 부모가 돌거나 커져도 자식의 공간 값을 지킨다. maxPoseWeights[p]는 pose p의 본 가중
// 최댓값이다(BlendCurvesPerBoneFilter가 쓴다 — 0에서 시작).
//
// 사용 예:
//   if (auto blended = BlendPosesPerBoneFilter(skeleton, base, layers, current.View(),
//                                              PerBoneBlendFlags::MeshSpaceRotation, bones, out,
//                                              maxPoseWeights, scratch);
//       !blended) { return blended; }
//
// 결과: blendPoses가 비면 out = base(목록 본)이고 maxPoseWeights는 건드리지 않는다. mesh·root
// 공간의 작업 버퍼 할당이 실패하면 그 오류이고 out·maxPoseWeights는 그대로다(쓰기 전에 할당한다).
// 계약(ROCKS_ASSERT): base·out·각 blendPoses·weights 길이는 본 수, maxPoseWeights 길이는 blendPoses
// 수, sourceIndex < blendPoses 수, out은 base·blendPoses와 다른 버퍼다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BlendPosesPerBoneFilter(const PoseSkeleton& skeleton, Span<const Transform3f> base,
                        Span<const Span<const Transform3f>> blendPoses,
                        Span<const BoneMaskWeight> weights, PerBoneBlendFlags flags,
                        Span<const uint16> bones, Span<Transform3f> out, Span<float> maxPoseWeights,
                        PerBoneBlendScratch& scratch) noexcept;

} // namespace rocks
