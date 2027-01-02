#include <EditorBackend/Commands/EditCommands.h>

#include "../InlineObjects/InlineObjectSweep.h"
#include "CommandValidation.h"

#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

// 함수 편집 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표 — MeshEditor
// MXR7, UE FScopedTransaction + UObject::Modify + 직접 쓰기).
namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(Rocks — UE는 부르는 쪽이 늘 글을 준다).
constexpr StringView EditFieldsTitle = "Edit Fields";

// 쓰기 문맥이다(EditObjects 쓰기 함수 — 대상마다 부른다). fields는 바뀐 대상에 통지할 최상위
// 필드, unchanged는 apply가 바꾸지 않았다고 한 대상 수, recordFailures는 편집 전의 기록 실패 수다.
struct FieldsWrite {
    const TransactionHistory& history;
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Span<const Guid> fields;
    const Delegate<Result<bool>(ObjectHandle, uint32)>& apply;
    uint32 unchanged = 0;
    uint64 recordFailures = 0;
};

EditWrite WriteFields(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<FieldsWrite*>(user);
    // 약한 바인딩의 대상이 앞 대상의 apply·hook 안에서 사라졌을 수 있다(Execute는 Fatal).
    if (!write.apply.IsBound()) {
        return EditWrite{
            .state = EditWriteState::NotWritten, .changed = false, .error = ErrorCode::Destroyed};
    }

    // 이번 편집의 앞선 값을 기록하지 못했으면 undo로 돌릴 수 없으므로 쓰지 않는다.
    if (write.history.RecordFailures() != write.recordFailures) {
        return EditWrite{.state = EditWriteState::NotWritten,
                         .changed = false,
                         .error = write.history.LastRecordError()};
    }

    auto applied = write.apply.Execute(object, objectIndex);
    if (!applied) {
        // 일부를 쓴 뒤 실패했을 수 있다 — 기록에 남겨 undo가 돌리게 한다(UE Modify가 먼저 기록하는
        // 것과 같다. 아무것도 바꾸지 않았다면 undo는 같은 값 교환이다).
        return EditWrite{
            .state = EditWriteState::Partial, .changed = true, .error = applied.Error()};
    }

    // 바꾸지 않은 대상은 쓰지 않은 것으로 알린다(기록부가 그 대상을 철회한다 — 모두 그렇다면 범위가
    // 기록 없이 닫힌다).
    if (!applied.Value()) {
        ++write.unchanged;
        return EditWrite{
            .state = EditWriteState::NotWritten, .changed = false, .error = ErrorCode::None};
    }

    // 직접 쓰기는 경로 쓰기처럼 필드 통지를 내지 않는다 — 여기서 낸다(EditObjects의 통지 묶음
    // 안이라 관찰자 After 뒤에 나간다, undo의 통지와 같다).
    for (const Guid& field : write.fields) {
        (void)write.registry.NotifyIfTarget(write.access, object, field);
    }

    return EditWrite{.state = EditWriteState::Written, .changed = true, .error = ErrorCode::None};
}

} // namespace

CommandResult EditCommands::EditFields(const CommandHeader& header,
                                       Span<const ObjectHandle> targets, Span<const Guid> fields,
                                       const Delegate<Result<bool>(ObjectHandle, uint32)>& apply,
                                       StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    if (!CheckTargets(*document, registry, access, targets, result, PlacedTargets::Allow)) {
        return result;
    }

    // 항목 상한은 경로 단계 상한과 같게 둔다(필드 목록은 짧다 — 스택 배열).
    if (fields.IsEmpty() || fields.Size() > MaxPropertyPathSteps || !apply.IsBound()) {
        Reject(result, CommandIssue::InvalidValue, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    PathStep steps[MaxPropertyPathSteps] = {};
    EditItem items[MaxPropertyPathSteps] = {};
    for (usize index = 0; index < fields.Size(); ++index) {
        if (fields[index] == Guid{}) {
            Reject(result, CommandIssue::InvalidValue, NoTargetIndex, ErrorCode::InvalidArgument);
            return result;
        }

        for (usize other = 0; other < index; ++other) {
            if (fields[other] == fields[index]) {
                Reject(result, CommandIssue::InvalidValue, NoTargetIndex,
                       ErrorCode::InvalidArgument);
                return result;
            }
        }

        steps[index] = PathStep{.fieldId = fields[index]};
        const PropertyPath path{.steps = Span<const PathStep>(&steps[index], 1)};
        if (!CheckFieldIssue(*document, targets, path, ToEditOrigin(header.origin), result) ||
            !CheckField(*document, registry, access, allocator_, targets, path,
                        ToEditOrigin(header.origin), result, fields)) {
            return result;
        }

        // apply는 setter를 지나지 않는다 — ReadOnly·setter 필드는 쓰지 않는다(setter의 같은 값
        // 생략·Apply·통지를 건너뛰게 된다).
        for (uint32 target = 0; target < targets.Size(); ++target) {
            PathFieldChain chain;
            if (auto resolved = ResolvePathFields(registry, access, targets[target], path, chain);
                !resolved) {
                Reject(result, CommandIssue::UnknownField, target, resolved.Error());
                return result;
            }

            if (HasFlag(chain.effectiveFlags[0], FieldFlags::ReadOnly) || chain.topSetter) {
                Reject(result, CommandIssue::NotEditable, target);
                return result;
            }
        }

        items[index] = EditItem{.path = path, .kind = EditChangeKind::Committed};
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    detail::InlineObjectSweep sweep(allocator_, *document);
    if (auto prepared = sweep.Prepare(targets, fields); !prepared) {
        Fail(result, prepared.Error());
        return result;
    }

    const bool nested = history.IsOpen();
    const StringView scopeTitle = title.IsEmpty() ? EditFieldsTitle : title;
    auto begun = history.Begin(scopeTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    FieldsWrite write{.history = history,
                      .registry = registry,
                      .access = access,
                      .fields = fields,
                      .apply = apply,
                      .unchanged = 0,
                      .recordFailures = history.RecordFailures()};
    const EditRequest request{.objects = targets,
                              .items = Span<const EditItem>(items, fields.Size()),
                              .origin = ToEditOrigin(header.origin)};
    auto edited = EditObjects(registry, access, request, WriteFields, &write);
    if (!edited) {
        Fail(result, edited.Error());
    } else {
        result.outcome = edited.Value();
        result.outcome.unchanged += write.unchanged;
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    // 쓴 대상 없이 실패했으면 일부 쓴 값을 되돌리고 기록을 남기지 않는다. 바깥 범위가 열려 있으면
    // 취소가 바깥 편집까지 되돌리므로 기록에 남긴다.
    const EditOutcome& outcome = result.outcome;
    if (!nested && outcome.written == 0 && outcome.failed + outcome.partial > 0) {
        (void)CancelFailedEdit(history, begun.Value(), scopeTitle);
    } else {
        detail::CloseInlineEdit(sweep, history, begun.Value(), nested, scopeTitle, result);
    }

    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
