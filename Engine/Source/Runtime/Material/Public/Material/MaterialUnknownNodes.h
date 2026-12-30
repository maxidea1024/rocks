#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialNodeSnapshot.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

// 그래프에서 등록되지 않은 종류의 노드다(Docs/Design/Terrain 14.6.1절 "모듈이 없을 때"). 그 종류를
// 등록하는 모듈이 올라오지 않으면 생긴다. 노드의 속성은 그대로 남지만 무엇을 참조하는지는 알 수
// 없으므로, 참조를 다시 모으는 쪽은 있던 참조를 지우면 안 된다.
struct MaterialUnknownNodes {
    // 노드 수다. 0이면 나머지는 뜻이 없다.
    usize count = 0;
    // 처음 나온 노드와 그 종류다.
    Guid node{};
    Name type;
};

// document의 모든 그래프에서 nodes에 없는 종류의 노드를 센다. NodeGraph의 공통 종류("Graph."으로
// 시작 — 재경유 등)는 등록이 필요 없으므로 세지 않는다. 오류: 이름 조회 오류, 할당 실패.
//
// 사용 예:
//   auto unknown = FindUnknownMaterialNodes(*nodes, *registry.Names(), material.graph);
//   if (unknown && unknown.Value().count > 0) { ... }
ROCKS_MATERIAL_API Result<MaterialUnknownNodes>
FindUnknownMaterialNodes(const material::MaterialNodeSnapshot& nodes, NamePool& names,
                         const nodegraph::GraphDocument& document) noexcept;

} // namespace rocks
