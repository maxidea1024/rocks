#pragma once

#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

// 주석 상자를 만드는 노드 항목이다(Docs/Design/NodeGraph 11.4.12절 GD-V92 — UE
// FMaterialGraphSchemaAction_NewComment). 캔버스의 노드 메뉴가 스스로 넣고, 팔레트에는 호스트가
// 넣는다. 고르거나 끌어 놓으면 고른 노드를 감싸고, 고른 것이 없으면 그 자리에 빈 상자를 만든다.
//
// 사용 예(팔레트 항목 모으기):
//   (void)nodegraph::CollectNodeTypeActions(registry, domain, allocator, entries);
//   (void)entries.TryPushBack(MakeCommentAction(false));
//
// wrapsSelection이 참이면 이름과 툴팁이 고른 노드를 감싼다고 알린다(팔레트는 늘 거짓 — UE와 같다).
// 수명: 글은 정적이다.
ROCKS_GRAPHVIEW_API nodegraph::GraphActionEntry MakeCommentAction(bool wrapsSelection) noexcept;

} // namespace rocks::editor
