#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

// 항목의 노드를 만드는 키를 글로 준다(Docs/Design/NodeGraph 11.4.13절 GD-V104 — 팔레트 행의 오른쪽
// 끝에 보인다). 키가 없으면 빈 Text다.
//
// 사용 예:
//   palette->SetKeyTextSource(GraphActionKeyText::CreateLambda(
//       [&keys](const nodegraph::GraphActionEntry& entry) noexcept { return keys.TextOf(entry);
//       }));
using GraphActionKeyText = Delegate<Text(const nodegraph::GraphActionEntry& entry)>;

} // namespace rocks::editor
