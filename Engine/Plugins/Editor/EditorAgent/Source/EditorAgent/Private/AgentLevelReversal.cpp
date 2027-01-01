#include "AgentLevelReversal.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

namespace rocks::editor {

namespace {

constexpr StringView UndoTitle = "Undo Assistant Changes";
constexpr StringView RedoTitle = "Redo Assistant Changes";

AgentChangeState StateOf(ReversalKeep keep) noexcept {
    switch (keep) {
    case ReversalKeep::None:
        return AgentChangeState::Applied;
    case ReversalKeep::AlreadyReversed:
        return AgentChangeState::Reversed;
    case ReversalKeep::RemovedLater:
        return AgentChangeState::RemovedLater;
    case ReversalKeep::CreatedObjectKept:
        return AgentChangeState::ObjectKept;
    case ReversalKeep::EditedLater:
    case ReversalKeep::Excluded:
        break;
    }

    return AgentChangeState::EditedLater;
}

const RefusedReversal* RefusalOf(const ReversalPlan& plan, uint64 transaction) noexcept {
    for (const RefusedReversal& refused : plan.refused) {
        if (refused.transaction == transaction) {
            return &refused;
        }
    }

    return nullptr;
}

bool IsIncluded(void* user, ObjectHandle object, Guid field) noexcept {
    for (const AgentChangeKey& key : *static_cast<const Span<const AgentChangeKey>*>(user)) {
        if (key == AgentChangeKey{object, field}) {
            return false;
        }
    }

    return true;
}

} // namespace

AgentReversalBlock AgentLevelReversal::Block() const noexcept {
    const EditDocument& document = *editor_.levels->Document();
    if (editor_.tryout != nullptr && editor_.tryout->IsTryoutInProgress()) {
        return AgentReversalBlock::GameRunning;
    }

    if (document.IsReadOnly()) {
        return AgentReversalBlock::ReadOnly;
    }

    const TransactionHistory& history = document.History();
    return history.Depth() != 0 || !history.CheckCommandEntry() ? AgentReversalBlock::UserEditing
                                                                : AgentReversalBlock::None;
}

Result<void> AgentLevelReversal::Collect(Span<const AgentLevelEditRecord> edits,
                                         Array<uint64>& out) const noexcept {
    for (const AgentLevelEditRecord& edit : edits) {
        if (edit.world != world_ || edit.transaction == 0) {
            continue;
        }

        if (auto added = out.TryPushBack(edit.transaction); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

AgentReversalBlock AgentLevelReversal::Judge(Span<const AgentLevelEditRecord> edits,
                                             AgentChangeSummary& summary) noexcept {
    Array<uint64> transactions(allocator_);
    if (editor_.levels == nullptr || !editor_.levels->IsOpen() || !Collect(edits, transactions) ||
        transactions.IsEmpty()) {
        return AgentReversalBlock::OtherLevel;
    }

    ReversalPlan plan(allocator_);
    TransactionHistory& history = editor_.levels->Document()->History();
    if (!history.PlanReversal(transactions.View(), {}, plan)) {
        // 기록이 바쁘다. 끝나면 다시 묻는다.
        return AgentReversalBlock::UserEditing;
    }

    for (const ReversalItem& item : plan.items) {
        summary.Mark({item.object, item.field}, StateOf(item.keep));
    }

    // 사용자가 Ctrl+Z로 거래째 되돌린 것은 계획에 들지 않는다.
    usize lost = 0;
    for (const AgentLevelEditRecord& edit : edits) {
        const RefusedReversal* const refused = RefusalOf(plan, edit.transaction);
        if (edit.world != world_ || refused == nullptr) {
            continue;
        }

        if (refused->reason != ReversalRefusal::Undone) {
            ++lost;
            continue;
        }

        for (const AgentLevelChange& change : edit.changes) {
            summary.Mark({change.target, change.slot}, AgentChangeState::Undone);
        }
    }

    const AgentReversalBlock block = Block();
    return block == AgentReversalBlock::None && lost == transactions.Size()
               ? AgentReversalBlock::TooOld
               : block;
}

AgentReversalResult AgentLevelReversal::Reverse(Span<const uint64> transactions,
                                                Span<const AgentChangeKey> excluded,
                                                StringView title, CommandOrigin origin) noexcept {
    const ReversalFilter filter =
        excluded.IsEmpty() ? ReversalFilter{} : ReversalFilter{&IsIncluded, &excluded};
    CommandHeader header;
    header.document = editor_.levels->Document()->Id();
    header.origin = origin;
    AgentReversalResult result;
    result.command =
        editor_.levels->Commands().Reverse(header, transactions, filter, title, &result.outcome);
    return result;
}

AgentReversalResult AgentLevelReversal::Undo(Span<const AgentLevelEditRecord> edits,
                                             Span<const AgentChangeKey> excluded,
                                             CommandOrigin origin) noexcept {
    Array<uint64> transactions(allocator_);
    AgentReversalResult result;
    result.command.status = CommandStatus::Rejected;
    if (editor_.levels == nullptr || !editor_.levels->IsOpen()) {
        return result;
    }

    if (auto collected = Collect(edits, transactions); !collected) {
        result.command.status = CommandStatus::Failed;
        result.command.error = collected.Error();
        return result;
    }

    return Reverse(transactions.View(), excluded, UndoTitle, origin);
}

AgentReversalResult AgentLevelReversal::Redo(Span<const AgentLevelEditRecord> edits,
                                             CommandOrigin origin) noexcept {
    Array<uint64> transactions(allocator_);
    Array<uint64> reversals(allocator_);
    AgentReversalResult result;
    result.command.status = CommandStatus::Rejected;
    if (editor_.levels == nullptr || !editor_.levels->IsOpen()) {
        return result;
    }

    auto found = Collect(edits, transactions);
    if (found) {
        found =
            editor_.levels->Document()->History().AppendReversals(transactions.View(), reversals);
    }

    if (!found) {
        result.command.status = CommandStatus::Failed;
        result.command.error = found.Error();
        return result;
    }

    return Reverse(reversals.View(), {}, RedoTitle, origin);
}

} // namespace rocks::editor
