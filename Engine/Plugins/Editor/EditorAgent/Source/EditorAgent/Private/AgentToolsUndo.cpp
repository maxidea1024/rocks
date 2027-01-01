#include "AgentLevelEdit.h"
#include "AgentObjectText.h"
#include "AgentRemoteEdit.h"
#include "AgentTools.h"
#include "AgentValueWriter.h"

#include <Core/Hash/TypeHash.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>

// undo 도구다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.7절). 자기가 한 거래만 되돌리고 그
// 뒤에 사용자가 한 일은 남긴다.
namespace rocks::editor {

namespace {

enum class DoneState : uint8 {
    Applied,  // 되돌릴 것이 있다
    Undone,   // 되돌려져 있다
    ByUser,   // 사용자가 거래째 되돌렸다. 사용자의 redo에 있다
    Kept,     // 모두 뒤에 고쳐져서 되돌릴 것이 없다
    Forgotten // 기록에 없거나 그 앞으로 돌아갈 수 없다
};

DoneState StateOf(const ReversalPlan& plan) noexcept {
    if (!plan.refused.IsEmpty()) {
        return plan.refused[0].reason == ReversalRefusal::Undone ? DoneState::ByUser
                                                                 : DoneState::Forgotten;
    }

    if (plan.reversible > 0) {
        return DoneState::Applied;
    }

    for (const ReversalItem& item : plan.items) {
        if (item.keep != ReversalKeep::AlreadyReversed) {
            return DoneState::Kept;
        }
    }

    return DoneState::Undone;
}

} // namespace

uint64 AgentTools::ReversalStamp() const noexcept {
    if (editor_.levels == nullptr || !editor_.levels->IsOpen()) {
        return HashCombine(world_, 0);
    }

    const EditDocument& document = *editor_.levels->Document();
    const bool editing = IsUserEditing();
    const uint64 flags = (editing ? 1u : 0u) | (IsTryoutRunning() ? 2u : 0u) |
                         (document.IsReadOnly() ? 4u : 0u) | 8u;
    return HashCombine(HashCombine(world_, flags), editing ? 0 : document.Revision());
}

uint64 AgentTools::NextDone(const AgentCall& call, bool redo, StringBuilderBase& why) noexcept {
    Array<uint64> done(allocator_);
    Result<void> listed = done.TryAppend(call.done);
    for (const Done& known : done_) {
        if (listed && call.done.IsEmpty() && known.connection == call.connection) {
            listed = done.TryPushBack(known.transaction);
        }
    }

    if (!listed) {
        why.Append("out of memory");
        return 0;
    }

    // 마지막에 한 것부터 본다. 다시 하기는 이어서 되돌린 것 가운데 가장 먼저 한 것이다.
    TransactionHistory& history = editor_.levels->Document()->History();
    uint64 undone = 0;
    for (usize index = done.Size(); index > 0; --index) {
        const uint64 transaction = done[index - 1];
        ReversalPlan plan(allocator_);
        if (auto planned = history.PlanReversal(Span<const uint64>(&transaction, 1), {}, plan);
            !planned) {
            why.Append("the user is editing; try again");
            return 0;
        }

        const DoneState state = StateOf(plan);
        if (state == DoneState::ByUser) {
            continue;
        }

        if (state == DoneState::Undone) {
            undone = redo ? transaction : 0;
            continue;
        }

        if (redo) {
            break;
        }

        if (state == DoneState::Applied) {
            return transaction;
        }

        why.AppendFormat("\"{}\" ", history.TitleOf(transaction));
        why.Append(state == DoneState::Kept
                       ? "stays because the user changed everything in it later"
                       : "is no longer in the undo history");
        return 0;
    }

    if (undone == 0) {
        why.Append(redo ? "you have nothing to redo" : "you have no edits to undo in this level");
    }

    return undone;
}

bool AgentTools::Undo(const AgentCall& call, StringBuilderBase& out) noexcept {
    if (IsTryoutRunning()) {
        static_cast<void>(
            out.TryAppend("The game is running in the editor. Ask the user to stop it."));
        return false;
    }

    const bool redo = AgentFlagArgument(call.arguments, "redo");
    AgentLevelEditRecord edit(allocator_);
    edit.world = world_;
    edit.transaction = NextDone(call, redo, out);
    if (edit.transaction == 0) {
        return false;
    }

    // 무엇이 되돌아갔는지는 부른 쪽도 모른다. 사용자가 고친 것처럼 알린다.
    changes_.SetSource(AgentChangeByUser);
    EditDocument& document = *editor_.levels->Document();
    const RemoteEditScope remote(document);
    AgentLevelReversal reversal = Reversal();
    const Span<const AgentLevelEditRecord> edits(&edit, 1);
    const AgentReversalResult result = redo ? reversal.Redo(edits, CommandOrigin::Remote)
                                            : reversal.Undo(edits, {}, CommandOrigin::Remote);
    if (!result.command.IsSuccess()) {
        WriteAgentCommandFailure(result.command, out);
        return false;
    }

    static_cast<void>(out.TryAppendFormat("{} \"{}\"\n", redo ? "redid" : "undid",
                                          document.History().TitleOf(edit.transaction)));
    if (result.outcome.kept > 0) {
        static_cast<void>(
            out.TryAppendFormat("{} of its changes stay: they were edited later or undone before\n",
                                result.outcome.kept));
    }

    return true;
}

} // namespace rocks::editor
