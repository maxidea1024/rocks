#include "CommandValidation.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>

namespace rocks::editor {

CommandResult StartResult(const CommandHeader& header) noexcept {
    CommandResult result;
    result.requestId = header.requestId;
    return result;
}

void Reject(CommandResult& result, CommandIssue issue, uint32 target, ErrorCode error) noexcept {
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    result.targetIndex = target;
    result.error = error;
}

void Fail(CommandResult& result, ErrorCode error) noexcept {
    result.status = CommandStatus::Failed;
    result.error = error;
}

// 명령 진입 거부(TransactionHistory::CheckCommandEntry·EditDocument::CheckSelectionEntry)의
// 이유다: 스레드·문맥은 WrongThread, 종료는 ShuttingDown, 그 밖(묶음 게시 구간·적용 중·기록 통지
// 중·열린 편집·진행 중인 끌기)은 Busy다. 원인 오류는 결과의 error에 싣는다.
CommandIssue EntryIssue(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::WrongThread:
    case ErrorCode::WrongContext:
        return CommandIssue::WrongThread;
    case ErrorCode::ShuttingDown:
        return CommandIssue::ShuttingDown;
    default:
        return CommandIssue::Busy;
    }
}

bool CheckDocument(const EditDocuments& documents, const CommandHeader& header, bool mutates,
                   EditDocument*& document, CommandResult& result, bool allowInteractive) noexcept {
    document = documents.Find(header.document);
    if (document == nullptr) {
        Reject(result, CommandIssue::UnknownDocument);
        return false;
    }

    TransactionHistory& history = document->History();
    if (auto entered = history.CheckCommandEntry(allowInteractive); !entered) {
        Reject(result, EntryIssue(entered.Error()), NoTargetIndex, entered.Error());
        return false;
    }

    if (mutates && document->IsReadOnly()) {
        Reject(result, CommandIssue::ReadOnly);
        return false;
    }

    if (header.origin == CommandOrigin::Remote && !document->AcceptsRemote()) {
        Reject(result, CommandIssue::NotPermitted);
        return false;
    }

    // 원격 명령이 남의 묶음에 조용히 섞이지 않게 한다(18.6절 4단계).
    const uint64 open = history.OpenId();
    if ((header.transactionId != 0 && header.transactionId != open) ||
        (header.origin == CommandOrigin::Remote && header.transactionId == 0 && open != 0)) {
        Reject(result, CommandIssue::TransactionMismatch);
        return false;
    }

    return true;
}

// 명령이 연 범위를 닫는다(18.6절 범위 규칙): 늘 End다. 쓴 것은 기록에 남고, 쓴 것 없이 깊이 0에서
// 연 범위는 End가 버린다(확정 기록 0건 — Cancel과 같은 결과이고 열린 편집 Busy가 없다).
void CloseScope(TransactionHistory& history, uint64 id) noexcept {
    if (auto ended = history.End(id); !ended) {
        Log::Warning(LogEditorBackend, "A command could not end its transaction ({Error})",
                     ErrorCodeName(ended.Error()));
    }
}

// 18.6절 5단계다.
bool CheckTargets(const EditDocument& document, ObjectRegistry& registry,
                  const ObjectAccessContext& access, Span<const ObjectHandle> targets,
                  CommandResult& result) noexcept {
    if (targets.IsEmpty()) {
        Reject(result, CommandIssue::NoTargets);
        return false;
    }

    for (uint32 index = 0; index < targets.Size(); ++index) {
        const ObjectHandle target = targets[index];
        if (target.IsNull() || !registry.OwnsHandle(target)) {
            Reject(result, CommandIssue::NotInDocument, index);
            return false;
        }

        auto state = registry.InspectLifecycle(access, target);
        if (!state || state.Value() != ObjectLifecycle::Alive) {
            Reject(result, CommandIssue::StaleTarget, index,
                   state ? ErrorCode::Destroyed : state.Error());
            return false;
        }

        if (!document.Contains(target)) {
            Reject(result, CommandIssue::NotInDocument, index);
            return false;
        }
    }

    return true;
}

// 기대 revision이 다르면 Conflict로 채우고 참이다(18.6절 8단계 — 대상별 지금 값).
bool CheckRevision(const CommandHeader& header, const EditDocument& document,
                   CommandResult& result) noexcept {
    if (header.expectedRevision == AnyRevision || header.expectedRevision == document.Revision()) {
        return false;
    }

    result.status = CommandStatus::Conflict;
    result.revision = document.Revision();
    return true;
}

} // namespace rocks::editor
