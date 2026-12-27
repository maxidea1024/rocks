#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MeshTools/StaticMeshBuilder.h>

// 정적 메시의 삼각형을 공간으로 모으는 쿠킹 단계다(Docs/Design/Renderer 36.7.2절 VC8b).
namespace rocks {

// built의 섹션마다 삼각형 순서를 바꿔, 앞에서부터 MeshClusterTriangles개씩 끊은 묶음이 좁은 공간에
// 모이게 한다. 삼각형 중심의 가장 긴 축으로 되풀이해 나누고, 나누는 자리는 묶음 크기의 배수다. 묶음
// 안에서는 원래 순서다. 묶음 하나 이하인 섹션은 그대로 둔다. 정점과 섹션 구간은 바뀌지 않는다. 같은
// 입력이면 같은 순서다(중심이 같으면 원래 순번으로 가른다).
//
// 사용 예(쿠킹 — 빌드와 패킹 사이):
//   if (auto ordered = OrderStaticMeshClusters(built, scratch); !ordered) { return ordered; }
//   if (auto packed = PackStaticMeshLod(built, ...); !packed) { return packed; }
//
// 오류: 할당 실패(built는 섹션 단위로 일부만 바뀌었을 수 있다 — 그래도 올바른 메시다).
// 스레드: 재진입할 수 있다(built와 scratch를 나눠 쓰지 않으면).
ROCKS_MESHTOOLS_API Result<void> OrderStaticMeshClusters(StaticMeshBuildResult& built,
                                                         Allocator& scratch) noexcept;

} // namespace rocks
