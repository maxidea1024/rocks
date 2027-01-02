#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 삼각형 묶음의 경계다(Docs/Design/MeshModeling 7.2절 — UE FGroupTopology). 묶음은 메시의 묶음 층
// 0에서 읽는다. 층이 없으면 모두 한 묶음이다. 상태가 없어 어느 스레드에서나 부른다.
//
// 사용 예(정점 둘 사이의 모서리에서 시작하는 고리를 고른다):
//   Array<uint32> loop(allocator);
//   if (auto found = CollectGroupEdgeLoop(mesh, mesh.FindEdge(from, to), loop); !found) { return
//   found; } if (!loop.IsEmpty()) { (void)selection.Set(MeshElementKind::Edge, loop.View()); }
namespace rocks {

class DynamicMesh;

// 두 묶음 사이의 모서리를 번호 차례로 edges에 채운다. 메시의 가장자리는 빠진다. 오류: 할당 실패.
ROCKS_MESHOPERATIONS_API Result<void> CollectGroupEdges(const DynamicMesh& mesh,
                                                        Array<uint32>& edges) noexcept;

// edge에서 두 쪽으로 경계를 따라간 모서리를 edges에 채운다(UE ExpandSelectionByEdgeLoops,
// ExpandSelectionByBoundaryLoops). edge도 든다. 둘레에 묶음이 넷인 정점에서는 맞은편 경계로 가고,
// 다른 갈림길과 메시의 가장자리에서 멈춘다. edge가 메시의 가장자리면 가장자리를 따라가고,
// 가장자리가 두 번 지나는 정점에서 멈춘다. edge가 모서리가 아니거나 경계도 가장자리도 아니면
// edges가 빈다. 오류: 할당 실패.
ROCKS_MESHOPERATIONS_API Result<void> CollectGroupEdgeLoop(const DynamicMesh& mesh, uint32 edge,
                                                           Array<uint32>& edges) noexcept;

} // namespace rocks
