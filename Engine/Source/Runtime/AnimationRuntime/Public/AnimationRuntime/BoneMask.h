#pragma once

#include <AnimationRuntime/BlendMaskEntry.h>
#include <AnimationRuntime/BoneMaskWeight.h>
#include <AnimationRuntime/BranchFilter.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 본별 마스크 가중 만들기다(Docs/Design/AnimationRuntime 7.9.2–7.9.3절, UE
// FAnimationRuntime::CreateMaskWeights·UpdateDesiredBoneWeight와 FAnimNode_LayeredBoneBlend의 pose
// 본 대응).
//
// 사용 예(필요한 본이 바뀔 때 만들고 매 프레임 가지 가중을 곱한다):
//   if (auto made = CreateBranchMaskWeights(table, filtersPerPose, skeletonWeights); !made) { ... }
//   MapMaskWeightsToPose(table, poseSkeleton, skeletonWeights.View(), desired.View());
//   UpdateDesiredBoneWeights(desired.View(), branchWeights, current.View());
namespace rocks {

class PoseSkeleton;
class SkeletonBoneTable;

// 가지 필터로 스켈레톤 본 표 가중을 만든다(UE CreateMaskWeights(FInputBlendPose)). poses[p]는 pose
// p의 필터 목록이다. out은 표 길이로 {0, 0}에서 시작해 pose 순·필터 순으로 가지 본마다
// sourceIndex = p, weight = clamp(weight + 증가 · (깊이 + 1), 0, 1)이다(증가 = blendDepth ≠ 0이면
// 1 / blendDepth, 아니면 1). 이름이 표에 없으면 그 필터를 건너뛴다.
//
// 결과: 할당 실패면 그 오류이고 out 내용은 정하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
CreateBranchMaskWeights(const SkeletonBoneTable& table, Span<const Span<const BranchFilter>> poses,
                        Array<BoneMaskWeight>& out) noexcept;

// 섞기 마스크로 스켈레톤 본 표 가중을 만든다(UE CreateMaskWeights(UBlendProfile) — BlendMask
// 방식). masks[k] 항목 순으로 이름이 표에 있으면 {k, scale}로 덮는다(clamp하지 않는다).
//
// 결과: 할당 실패면 그 오류이고 out 내용은 정하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
CreateBlendMaskWeights(const SkeletonBoneTable& table, Span<const Span<const BlendMaskEntry>> masks,
                       Array<BoneMaskWeight>& out) noexcept;

// 스켈레톤 본 표 가중을 pose 본 가중으로 옮긴다(UE UpdateCachedBoneData의 DesiredBoneBlendWeights).
// 메시 본은 MeshToSkeleton, 가상 본은 같은 이름의 표 가상 본 가중이고, 대응이 없으면 {0, 0}이다.
// 계약: skeletonWeights 길이는 표 길이, out 길이는 pose 본 수, 둘은 같은 스켈레톤에서
// 만들었다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API void MapMaskWeightsToPose(const SkeletonBoneTable& table,
                                                     const PoseSkeleton& poseSkeleton,
                                                     Span<const BoneMaskWeight> skeletonWeights,
                                                     Span<BoneMaskWeight> out) noexcept;

// 가지 가중을 곱한다(UE UpdateDesiredBoneWeight). out을 {0, 0}으로 채우고 본마다 w =
// poseWeights[desired.sourceIndex] · desired.weight가 의미 있으면(> 1e-5) {sourceIndex, w}다.
// 계약: desired와 out 길이가 같고 sourceIndex < poseWeights 길이다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API void UpdateDesiredBoneWeights(Span<const BoneMaskWeight> desired,
                                                         Span<const float> poseWeights,
                                                         Span<BoneMaskWeight> out) noexcept;

} // namespace rocks
