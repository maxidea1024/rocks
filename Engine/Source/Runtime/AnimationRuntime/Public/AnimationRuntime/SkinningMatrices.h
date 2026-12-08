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

} // namespace rocks
