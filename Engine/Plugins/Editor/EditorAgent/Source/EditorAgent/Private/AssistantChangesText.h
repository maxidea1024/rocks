#pragma once

#include "AgentChangeSummary.h"
#include "AgentFileReversal.h"
#include "AgentLevelReversal.h"

#include <Base/Types.h>
#include <Localization/Text.h>

// Changes 카드의 문구다. 비어 있으면 보일 것이 없다.
namespace rocks::editor {

// "14 actors, 28 fields, 2 files changed". 0인 것은 뺀다.
Text ChangesTitle(const AgentChangeSummary& summary, usize files) noexcept;
// 머리의 오른쪽에 두는 말이다. reverted는 저장된 것이고, 상태를 모를 때 쓴다.
Text ChangesDetail(const AgentChangeSummary& summary, bool reverted) noexcept;
// 줄 하나가 한 일이다.
Text ChangeText(const AgentChangeLine& line) noexcept;
// Actor를 만들었거나 지웠음을 이름 옆에 적는 말이다.
Text ChangeKindText(AgentLevelChangeKind kind) noexcept;
// 되돌릴 수 없는 줄의 까닭이다.
Text ChangeStateText(AgentChangeState state) noexcept;
// 단추가 꺼진 까닭이다. 켜져 있으면 비어 있다.
Text ChangesBlockText(AgentReversalBlock block, const AgentChangeSummary& summary) noexcept;
Text ChangedFileStateText(AgentFileState state) noexcept;
Text ChangedFileToolTip(AgentFileState state) noexcept;

} // namespace rocks::editor
