#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::texturegraph {

class TextureGraphNodeRegistry;

} // namespace rocks::texturegraph

namespace rocks::editor {

class GraphVisualRegistry;

// 텍스처 그래프 화면의 색 테이블을 만든다(Docs/Design/TextureGraph.ko.md 7.2절): 핀은 값 타입마다,
// 노드 제목은 메뉴 분류마다 다른 색이다. nodes는 Initialize가 끝난 것이고, 테이블은 nodes를
// 가리키지 않는다. 오류: 할당 실패.
//
// 사용 예:
//   auto visuals = MakeTextureGraphVisuals(allocator, nodes);
//   canvas->SetVisuals(visuals.Value());
Result<SharedPtr<const GraphVisualRegistry>>
MakeTextureGraphVisuals(Allocator& allocator,
                        const texturegraph::TextureGraphNodeRegistry& nodes) noexcept;

} // namespace rocks::editor
