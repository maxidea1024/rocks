#pragma once

#include <AnimationRuntime/BoneVisibility.h>
#include <AnimationRuntime/SkinningMatrix.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

class PoseSkeleton;

// LOD bone map 순 skinning 행렬을 out에 쓴다(Docs/Design/AnimationRuntime 9.2절, UE
// UpdateRefToLocalMatricesInner). out[i] = InvBind(b) × C(b)(b = boneMap[i], 행 벡터 — InvBind
// 먼저)이고 C(b)는 component[b]의 행렬이다. visibility가 비지 않았고 본이 Visible이 아니며 부모가
// 있으면 C(b)는 부모 C의 3×3을 0으로 한 것이다(부모 위치로 접힘).
//
// 인자: component는 pose 본 수 길이, inverseBindMatrices는 쿠킹 bulk(메시 본마다 float 16개 행
// 우선 = 메시 본 수 × 64 byte), boneMap 원소는 메시 본 번호, visibility는 비었거나 메시 본 수 길이,
// out은 boneMap과 같은 길이다(계약 — 어기면 assert). 할당하지 않는다.
//
// 사용 예:
//   ComputeSkinningMatrices(skeleton, component, inverseBind, lod.boneMap.View(), {},
//                           history.Current());
ROCKS_ANIMATIONRUNTIME_API void
ComputeSkinningMatrices(const PoseSkeleton& skeleton, Span<const Transform3f> component,
                        Span<const uint8> inverseBindMatrices, Span<const uint16> boneMap,
                        Span<const BoneVisibility> visibility, Span<SkinningMatrix> out) noexcept;

// 지난 프레임에 그린 skinning 행렬과 그 배치다. 둘은 길이가 같다.
struct FormerSkinningMatrices {
    // 메시 본 번호다. 오름차순이다(쿠킹한 LOD의 bone map).
    Span<const uint16> boneMap;
    Span<const SkinningMatrix> matrices;
};

// LOD가 바뀐 프레임의 이전 행렬을 새 배치로 구해 out에 쓴다(Docs/Design/EngineRuntime 30.9.7절).
// skinning 행렬은 본마다의 값이라 former에 있는 본은 그대로 옮긴다. 없는 본은 former에 있는 가장
// 가까운 조상 a를 따라 움직인 것으로 본다: 이전 M[b] = 지금 M[b] × 지금 M[a]⁻¹ × 이전 M[a]. 앞
// LOD는 그 정점을 조상에 붙여 그렸다. 그런 조상이 없거나 지금 M[a]를 뒤집을 수 없거나(숨긴 본, 크기
// 0인 본) 결과가 유한하지 않으면 그 본은 이전 = 지금이다.
//
// 인자: component부터 visibility까지는 current를 구한 ComputeSkinningMatrices와 같은 값이고, out은
// boneMap과 같은 길이다(계약 — 어기면 assert). 할당하지 않는다.
//
// 사용 예(BeginFrame과 EndFrame 사이):
//   Span<SkinningMatrix> previous = history.RewritePrevious();
//   if (!previous.IsEmpty()) {
//       RemapPreviousSkinningMatrices(skeleton, component, inverseBind, lod.boneMap.View(), {},
//                                     history.Current(), {formerBoneMap, formerMatrices},
//                                     previous);
//   }
ROCKS_ANIMATIONRUNTIME_API void RemapPreviousSkinningMatrices(
    const PoseSkeleton& skeleton, Span<const Transform3f> component,
    Span<const uint8> inverseBindMatrices, Span<const uint16> boneMap,
    Span<const BoneVisibility> visibility, Span<const SkinningMatrix> current,
    const FormerSkinningMatrices& former, Span<SkinningMatrix> out) noexcept;

} // namespace rocks
