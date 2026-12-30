#include <EditorBackend/Commands/CommandScope.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/EditorBackendLog.h>

namespace rocks::editor {

CommandResult FinishCommandScope(EditCommands& commands, DocumentId document, uint64 transactionId,
                                 CommandResult last, StringView action) noexcept {
    CommandHeader header;
    header.document = document;
    header.transactionId = transactionId;
    if (last.IsSuccess()) {
        const CommandResult ended = commands.EndTransaction(header);
        if (!ended.IsSuccess()) {
            return ended;
        }

        last.revision = ended.revision;
        return last;
    }

    const CommandResult cancelled = commands.CancelTransaction(header);
    if (cancelled.IsSuccess()) {
        return last;
    }

    // 바깥 범위가 열려 있으면 취소는 바깥의 몫이다. 바깥은 돌려준 실패를 보고 전체를 취소한다.
    if (cancelled.issue == CommandIssue::TransactionMismatch &&
        commands.EndTransaction(header).IsSuccess()) {
        return last;
    }

    Log::Error(LogEditorBackend,
               "A failed edit ({Action}) could not be cancelled ({Status}, {Issue}); the changes "
               "made so far are kept",
               action, CommandStatusName(cancelled.status), CommandIssueName(cancelled.issue));
    const CommandResult ended = commands.EndTransaction(header);
    if (!ended.IsSuccess()) {
        Log::Error(LogEditorBackend,
                   "The failed edit ({Action}) could not be closed either ({Status}, {Issue})",
                   action, CommandStatusName(ended.status), CommandIssueName(ended.issue));
    }

    return last;
}

} // namespace rocks::editor
