#pragma once

#include "AgentChangeSummary.h"
#include "AgentEditor.h"
#include "AgentLevelChange.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Transactions/ReversalPlan.h>

namespace rocks::editor {

// 지금은 레벨 편집을 되돌릴 수 없는 까닭이다.
enum class AgentReversalBlock : uint8 {
    None,
    OtherLevel, // 편집한 레벨이 열려 있지 않다. 다시 연 것도 그렇다
    TooOld,     // 명령 기록에서 밀려났거나 그 앞으로 돌아갈 수 없다
    GameRunning,
    UserEditing, // 사용자가 끌거나 고치는 중이다. 곧 끝난다
    ReadOnly,
    ChatWorking // 이 대화의 에이전트가 일하고 있다
};

struct AgentReversalResult {
    CommandResult command{};
    ReversalOutcome outcome{};
};

// 차례가 레벨에 한 편집을 거꾸로 쓴다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.7절). 뒤에
// 사용자가 고친 것은 남긴다. 되돌린 것은 undo 한 단계다.
//
// 상태를 갖지 않으므로 쓸 때마다 만든다(AgentTools::Reversal).
//
// 사용 예:
//   AgentLevelReversal reversal = tools.Reversal();
//   AgentChangeSummary summary(allocator);
//   if (summary.Build(edits) && reversal.Judge(edits, summary) == AgentReversalBlock::None) {
//       auto undone = reversal.Undo(edits, {}, CommandOrigin::User);
//   }
class AgentLevelReversal final {
public:
    AgentLevelReversal(Allocator& allocator, const AgentEditor& editor, uint64 world) noexcept
        : allocator_(allocator), editor_(editor), world_(world) {
    }

    // edits로 만든 summary의 줄마다 상태를 적는다. None이 아니어도 아는 만큼 적는다.
    AgentReversalBlock Judge(Span<const AgentLevelEditRecord> edits,
                             AgentChangeSummary& summary) noexcept;
    // excluded가 아닌 것을 되돌린다.
    AgentReversalResult Undo(Span<const AgentLevelEditRecord> edits,
                             Span<const AgentChangeKey> excluded, CommandOrigin origin) noexcept;
    // Undo로 되돌린 것을 다시 적용한다.
    AgentReversalResult Redo(Span<const AgentLevelEditRecord> edits, CommandOrigin origin) noexcept;

private:
    // 레벨이 열려 있을 때의 까닭이다.
    AgentReversalBlock Block() const noexcept;
    // 지금 World의 거래만 모은다. 실패는 할당 오류다.
    Result<void> Collect(Span<const AgentLevelEditRecord> edits, Array<uint64>& out) const noexcept;
    AgentReversalResult Reverse(Span<const uint64> transactions,
                                Span<const AgentChangeKey> excluded, StringView title,
                                CommandOrigin origin) noexcept;

    Allocator& allocator_;
    AgentEditor editor_;
    uint64 world_;
};

} // namespace rocks::editor
