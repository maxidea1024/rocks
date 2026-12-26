#pragma once

#include <Core/Text/StringView.h>

namespace rocks::material {

class MaterialNodeSnapshot;

// 종류가 type인 노드가 custom 출력 노드인지다(Docs/Design/MaterialSystem 6.11절 MS2d3 — UE
// UMaterialExpressionCustomOutput). 이런 노드는 어디에도 이어지지 않아도 결과에 쓰인다. nodes를
// 주면 모듈이 등록한 출력도 본다(Docs/Design/Terrain 14.6.1절).
//
// 사용 예:
//   if (IsMaterialCustomOutputNode("Material.TangentOutput", &catalog.Nodes())) { ... }
ROCKS_MATERIALCOMPILER_API bool
IsMaterialCustomOutputNode(StringView type, const MaterialNodeSnapshot* nodes = nullptr) noexcept;

} // namespace rocks::material
