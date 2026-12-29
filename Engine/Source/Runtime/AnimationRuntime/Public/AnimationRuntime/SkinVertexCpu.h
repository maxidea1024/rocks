#pragma once

#include <AnimationRuntime/SkinningMatrix.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>

namespace rocks {

class SkinnedMeshLodVertices;

// 스킨 정점 하나의 위치를 CPU에서 스키닝한다(UE GetTypedSkinnedVertexPosition — Docs/Design/Plume/
// 09-DataPorts/09.21.7-Pu8g4Foundation.ko.md). matrices는 LOD bone map 차례의 skinning 행렬
// (ComputeSkinningMatrices 결과)이다. 위치는 Σ w·(p·M)이다. 무게가 0인 칸은 더하지 않는다(값이
// 같다).
//
// 계약: matrices.Size() == lod.BoneMap().Size()(어기면 assert — 영향 번호로 바로 찾는다), vertex는
// 정점 수보다 작다.
//
// 사용 예(지금 행렬로 정점 0):
//   const Vec3 skinned = SkinVertexPositionCpu(lod, 0, history.Current());
//
// 스레드: 읽기만 한다.
ROCKS_ANIMATIONRUNTIME_API Vec3 SkinVertexPositionCpu(const SkinnedMeshLodVertices& lod,
                                                      uint32 vertex,
                                                      Span<const SkinningMatrix> matrices) noexcept;

// 스킨 정점 하나의 접선 기저를 CPU에서 스키닝한다(UE GetTypedSkinnedTangentBasis — EN
// SkinnedMeshComponent.cpp 6180). X = Tangent, Z = Normal, Y = Cross(Z, X) × BinormalSign을 각각
// Σ w·(v·M의 3×3)로 바꾼다. 정규화하지 않는다(UE와 같다 — 쓰는 쪽이 정한다).
//
// 계약: SkinVertexPositionCpu와 같다.
ROCKS_ANIMATIONRUNTIME_API void SkinVertexBasisCpu(const SkinnedMeshLodVertices& lod, uint32 vertex,
                                                   Span<const SkinningMatrix> matrices, Vec3& outX,
                                                   Vec3& outY, Vec3& outZ) noexcept;

} // namespace rocks
