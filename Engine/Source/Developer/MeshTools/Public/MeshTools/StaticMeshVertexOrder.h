#pragma once

#include <Core/Result.h>
#include <MeshTools/StaticMeshBuilder.h>

// 정적 메시 LOD의 삼각형·정점 순서다(Docs/Design/MeshAnimationAssets 5.7.3절).
namespace rocks {

// 순서 규칙의 버전이다(결과 bit가 바뀌면 올린다 — 쿠킹 키가 쓴다).
inline constexpr uint32 StaticMeshVertexOrderVersion = 2;

// 섹션마다 삼각형 순서를 GPU 정점 cache에 맞추고, 그 순서를 지키면서 가까운 삼각형끼리 묶음으로
// 모은 뒤(OrderStaticMeshClusters — Docs/Design/Renderer 36.7.2절), 정점을 처음 쓰이는 순서로 다시
// 놓는다. 쓰이지 않는 정점은 뺀다. 섹션의 삼각형 집합·감는 방향·머티리얼과 정점의 값은 그대로다.
//
// 쿠킹이 패킹 바로 앞에서 부른다. 뒤 LOD를 줄이는 바탕으로는 순서를 바꾸기 전 결과를 쓴다. 그래야
// 굽기 LOD(BuildStaticMeshBakeLods)와 축소 결과가 같다.
//
// 오류: 정점 배열 크기나 index가 맞지 않으면 InvalidArgument다. 할당 실패는 그 오류다. 실패하면
// built를 버려야 한다(순서가 섞여 있을 수 있다).
//
// 사용 예:
//   if (auto ordered = OptimizeStaticMeshOrder(built, allocator); !ordered) { return ordered; }
//   PackStaticMeshLod(built, settings, sections, color, bytes, lod);
ROCKS_MESHTOOLS_API Result<void> OptimizeStaticMeshOrder(StaticMeshBuildResult& built,
                                                         Allocator& scratch) noexcept;

} // namespace rocks
