#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>

// Subgraph에 쓰는 세 노드의 이름이다(Docs/Design/Foliage 21.10절). 핀이 설정에 따라 달라 노드
// 종류의 표(PlantNodeTypes)에는 없고 PlantGraphCatalog가 따로 등록한다. 모두 저장되는 이름이라
// 바꾸지 않는다.
namespace rocks::plant {

inline constexpr StringView PlantGraphInputNodeType = "Plant.GraphInput";
inline constexpr StringView PlantGraphOutputNodeType = "Plant.GraphOutput";
inline constexpr StringView PlantSubgraphNodeType = "Plant.Subgraph";

// Graph Input의 선택 입력이다. 이 그래프를 혼자 볼 때만 쓴다. 출력은 PlantNodeOutputPin이다.
inline constexpr StringView PlantGraphInputPreviewPin = "Preview";
// Graph Output의 입력이다.
inline constexpr StringView PlantGraphOutputPin = "In";

// Subgraph 노드의 핀 키다. id는 안쪽 그래프의 Graph Input이나 Graph Output 노드다. 오류: 이름을
// 더하지 못함.
ROCKS_PLANTGRAPHTOOLS_API Result<Name> PlantSubgraphPinKey(NamePool& names,
                                                           const Guid& id) noexcept;

} // namespace rocks::plant
