#pragma once

#include <Base/Compiler.h>
#include <Cloth/ClothRenderDeformInput.h>
#include <Cloth/ClothRenderVertex.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 천 결과를 렌더 정점에 얹는 CPU 참조다(Docs/Design/ClothSimulation 14.2절 — UE
// GpuSkinVertexFactory.ush의 천 갈래 ClothingPosition·SkinTangents를 double로). 렌더 구현(CX8b)은
// GPU 결과를 이 함수와 대조한다.
namespace rocks {

// input의 skin 결과에 천 결과를 얹어 out에 쓴다(정점 순). 영향 0이 skin만(sourceIndices[3] =
// ClothRenderMappingSkinOnly)인 정점은 skin 그대로다. 그 밖은 영향마다 무게중심·법선 방향 거리로
// 천 위 점을 만들어 가중 평균하고, 천 공간 → 컴포넌트로 옮겨 blendWeight × 정적 비율로 skin과
// 섞는다. 기저는 법선·tangent 끝점에서 만들어 같은 무게로 섞는다(정규화하지 않는다 — UE와 같음).
// 이전 프레임 위치는 이전 천 결과·이전 clothToLocal로 한 번 더 부른다.
//
// 사용 예:
//   Array<ClothRenderVertex> deformed(allocator);
//   if (!deformed.TryResize(input.skinned.Size())) { ... }
//   if (auto applied = ApplyClothToRenderVertices(input, deformed.View()); !applied) { ... }
//
// 오류: influenceCount가 1·5가 아님, mappings 길이 ≠ skinned 길이 × influenceCount, out 길이 ≠
// skinned 길이, simNormals 길이 ≠ simPositions 길이, 쓰는 영향(영향 0이 천 정점인 정점의 천 영향)의
// 앞 세 번호가 천 입자 수 이상 — 모두 InvalidArgument이고 out을 건드리지 않는다. out은 skinned와
// 같은 배열이어도 된다.
ROCKS_CLOTH_API Result<void> ApplyClothToRenderVertices(const ClothRenderDeformInput& input,
                                                        Span<ClothRenderVertex> out) noexcept;

} // namespace rocks
