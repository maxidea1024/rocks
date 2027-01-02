#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::editor {

class GraphVisualRegistry;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNodeRegistry;

// 식물 그래프 화면의 색이다: 핀은 값의 형식마다, 노드 제목은 메뉴 분류마다 다르다. nodes는
// Initialize가 끝난 것이고, 결과는 nodes를 가리키지 않는다. 오류: 할당 실패.
//
// 사용 예:
//   auto visuals = MakePlantGraphVisuals(allocator, nodes);
//   canvas->SetVisuals(visuals.Value());
Result<SharedPtr<const editor::GraphVisualRegistry>>
MakePlantGraphVisuals(Allocator& allocator, const PlantGraphNodeRegistry& nodes) noexcept;

} // namespace rocks::plant
