#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <MeshOperations/EditedBoneWeights.h>

// 정점의 가중치를 통째로 고치는 계산이다(Docs/Design/MeshModeling 7.4절 — UE
// USkinWeightsPaintTool의 AverageWeights, NormalizeWeights, PruneWeights, ClampInfluences,
// HammerWeights). 상태가 없어 어느 스레드에서나 부른다.
//
// 사용 예(고른 정점을 반만 평균 쪽으로 옮긴다):
//   EditedBoneWeights average;
//   if (auto made = AverageWeights(allocator, vertices, weights, average); !made) { return made; }
//   for (const uint32 vertex : vertices) {
//       weights[vertex] = BlendWeights(weights[vertex], average, 0.5f);
//   }
namespace rocks {

class DynamicMesh;

// vertices의 가중치를 본마다 평균한다. 본이 12개를 넘으면 작은 것을 버리고 합을 1로 맞춘다.
// weights는 정점 번호로 찾는다. vertices가 비면 루트다. 오류: 할당 실패.
ROCKS_MESHOPERATIONS_API Result<void> AverageWeights(Allocator& allocator,
                                                     Span<const uint32> vertices,
                                                     Span<const EditedBoneWeights> weights,
                                                     EditedBoneWeights& out) noexcept;

// from에서 to로 amount(0–1로 자른다)만큼 간 값이다. 0이면 from 그대로고, 1이면 to에 없는 from의
// 본이 0으로 남아 기억된다.
ROCKS_MESHOPERATIONS_API EditedBoneWeights BlendWeights(const EditedBoneWeights& from,
                                                        const EditedBoneWeights& to,
                                                        float amount) noexcept;

// 합을 1로 맞춘다. 이미 1이면 한 비트도 바꾸지 않는다.
ROCKS_MESHOPERATIONS_API EditedBoneWeights
NormalizedWeights(const EditedBoneWeights& weights) noexcept;

// 가중치가 threshold보다 작은 본을 기억까지 지운다. 모두 지워지면 루트가 1이고, 남은 본이 모두
// 0이면 고르게 나눈다.
ROCKS_MESHOPERATIONS_API EditedBoneWeights PrunedWeights(const EditedBoneWeights& weights,
                                                         float threshold) noexcept;
// bone을 기억까지 지운다. 나머지는 PrunedWeights와 같다.
ROCKS_MESHOPERATIONS_API EditedBoneWeights WeightsWithoutBone(const EditedBoneWeights& weights,
                                                              uint32 bone) noexcept;
// 가중치가 큰 본 count(1 이상)개만 남긴다. 같으면 앞의 칸이 남는다.
ROCKS_MESHOPERATIONS_API EditedBoneWeights ClampedWeights(const EditedBoneWeights& weights,
                                                          uint32 count) noexcept;

// vertices마다 거기 들지 않은 가장 가까운 정점을 nearest에 쓴다. 거리는 모서리를 따라
// positions(정점 번호로 찾는다)에서 센다. 이어진 정점이 모두 vertices에 들었으면 InvalidMeshId다.
// 거리가 같으면 작은 번호다. 오류: positions의 길이가 VertexIdLimit이 아니면 InvalidArgument, 할당
// 실패.
ROCKS_MESHOPERATIONS_API Result<void> FindNearestOutside(const DynamicMesh& mesh,
                                                         Span<const Vec3d> positions,
                                                         Span<const uint32> vertices,
                                                         Array<uint32>& nearest) noexcept;

} // namespace rocks
