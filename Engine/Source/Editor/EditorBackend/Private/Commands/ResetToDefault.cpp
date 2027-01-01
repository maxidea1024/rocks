#include <EditorBackend/Commands/EditCommands.h>

#include "CommandValidation.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>

// 기본값 되돌리기 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표, 29장
// STD114·ST6c2 세부 3 — UE FPropertyHandleBase::ResetToDefault).
namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(UE PropertyHandleImpl.cpp "Reset to Default"와 같다).
constexpr StringView ResetToDefaultTitle = "Reset to Default";

constexpr EditChangeKind ResetKind = EditChangeKind::Committed | EditChangeKind::ResetToDefault;

} // namespace

CommandResult EditCommands::ResetToDefault(const CommandHeader& header,
                                           Span<const ObjectHandle> targets, PropertyPath path,
                                           StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    if (!CheckValueTargets(*document, registry, access, targets, path, ToEditOrigin(header.origin),
                           result, ResetKind)) {
        return result;
    }

    if (path.steps.IsEmpty() || path.steps.Size() > MaxPropertyPathSteps) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    if (!CheckField(*document, registry, access, allocator_, targets, path,
                    ToEditOrigin(header.origin), result, {}, ResetKind)) {
        return result;
    }

    // 되돌리기 단위는 저장 차이 단위다(선택자 없는 필드 단계 — 원소·키 자리는 머리 행이 한다).
    for (const PathStep& step : path.steps) {
        if (step.selector != PathSelector::None) {
            Reject(result, CommandIssue::TypeMismatch, NoTargetIndex, ErrorCode::Unsupported);
            return result;
        }
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    auto begun = history.Begin(title.IsEmpty() ? ResetToDefaultTitle : title);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    auto edited = document->RevertToDefault(targets, path, allocator_, ToEditOrigin(header.origin));
    if (!edited) {
        Fail(result, edited.Error());
    } else {
        result.outcome = edited.Value();
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
