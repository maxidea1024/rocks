#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

// 값을 보일 수 있는 입력 핀 하나다(Docs/Design/NodeGraph 11.4.22절 GD-V166).
struct GraphPinValueEntry {
    Name pin{};
    // 표시 이름이다. 없으면 핀의 키다.
    Text name{};
    bool isConnected = false;
    // 저장한 값이 있는지다(기본값과 다르다).
    bool isStored = false;
};

// node의 입력 핀 가운데 값을 보일 수 있는 것을 핀의 차례대로 out에 모은다. 고아 핀은 들지 않는다.
// 노드가 없거나 핀을 읽지 못하면 빈 목록이다. out은 먼저 비운다. 오류: 할당 실패, 이름 읽기 실패.
//
// 사용 예:
//   Array<GraphPinValueEntry> pins(allocator);
//   if (auto read = model->Read()) {
//       auto listed = CollectGraphPinValues(allocator, read.Value().View(), graph, node, pins);
//   }
ROCKS_GRAPHVIEW_API Result<void> CollectGraphPinValues(Allocator& allocator,
                                                       const nodegraph::GraphReadView& view,
                                                       Guid graph, Guid node,
                                                       Array<GraphPinValueEntry>& out) noexcept;

} // namespace rocks::editor
