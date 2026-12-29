#pragma once

#include <Base/Compiler.h>
#include <Localization/Text.h>
#include <NodeGraph/NodeNameCheck.h>

namespace rocks::editor {

// 이름 칸에 보일 문제의 글이다(Docs/Design/NodeGraph 11.4.21절 GD-V162). 문제가 없으면 비었다.
// 캔버스의 이름 칸과 노드를 줄로 보이는 목록(Members 탭)이 같은 글을 쓴다. 노드가 아닌 것과도
// 겹칠 수 있는 이름이면 Taken은 부르는 쪽이 따로 말한다.
//
// 사용 예:
//   if (!check.IsValid()) { error = NodeNameIssueText(check); return false; }
ROCKS_GRAPHVIEW_API Text NodeNameIssueText(const nodegraph::NodeNameCheck& check) noexcept;

} // namespace rocks::editor
