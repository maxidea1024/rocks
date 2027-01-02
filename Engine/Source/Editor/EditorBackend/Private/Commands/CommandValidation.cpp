#include "CommandValidation.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Object/EditCondition.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

namespace {

// 대상 판정 오류(CanEditTargets가 대상을 풀지 못함)의 이유다.
CommandIssue TargetErrorIssue(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::Busy:
        return CommandIssue::Busy;
    case ErrorCode::StaleHandle:
    case ErrorCode::Destroyed:
        return CommandIssue::StaleTarget;
    default:
        return CommandIssue::NotEditable;
    }
}

// program이 fields 가운데 하나를 읽는가다.
bool ReadsAnyField(const EditConditionProgram& program, Span<const Guid> fields) noexcept {
    for (const EditConditionOp& op : program.ops) {
        if (op.code != EditConditionOpCode::LoadField) {
            continue;
        }

        for (const Guid& field : fields) {
            if (op.field == field) {
                return true;
            }
        }
    }

    return false;
}

// 1–4단계다(문은 보지 않는다).
bool CheckEntry(const EditDocuments& documents, const CommandHeader& header, bool mutates,
                EditDocument*& document, CommandResult& result, bool allowInteractive,
                bool allowExclusive) noexcept {
    document = documents.Find(header.document);
    if (document == nullptr) {
        Reject(result, CommandIssue::UnknownDocument);
        return false;
    }

    TransactionHistory& history = document->History();
    if (auto entered = history.CheckCommandEntry(allowInteractive, allowExclusive); !entered) {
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

} // namespace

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
                   EditDocument*& document, CommandResult& result, bool allowInteractive,
                   bool allowExclusive) noexcept {
    if (!CheckEntry(documents, header, mutates, document, result, allowInteractive,
                    allowExclusive)) {
        return false;
    }

    // 문이 있는 문서는 값만 고친다(EditDocumentGate).
    if (document->Gate() != nullptr) {
        Reject(result, CommandIssue::UnsupportedDocument);
        return false;
    }

    return true;
}

bool CheckDocument(const EditDocuments& documents, const CommandHeader& header, bool mutates,
                   DocumentEntry& document, CommandResult& result, bool allowInteractive) noexcept {
    EditDocument* found = nullptr;
    if (!CheckEntry(documents, header, mutates, found, result, allowInteractive, false)) {
        return false;
    }

    if (auto entered = document.Enter(*found); !entered) {
        Reject(result, EntryIssue(entered.Error()), NoTargetIndex, entered.Error());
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

EditWrite WrittenOf(Result<void> done) noexcept {
    if (!done) {
        return EditWrite{
            .state = EditWriteState::NotWritten, .changed = false, .error = done.Error()};
    }

    return EditWrite{.state = EditWriteState::Written, .changed = true, .error = ErrorCode::None};
}

// 18.6절 5단계다.
bool CheckTargets(EditDocument& document, ObjectRegistry& registry,
                  const ObjectAccessContext& access, Span<const ObjectHandle> targets,
                  CommandResult& result, PlacedTargets placed) noexcept {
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

    for (uint32 index = 0; placed == PlacedTargets::Refuse && index < targets.Size(); ++index) {
        if (const CommandIssue issue = document.TargetIssue(targets[index]);
            issue != CommandIssue::None) {
            Reject(result, issue, index);
            document.NotifyEditRefused(issue);
            return false;
        }
    }

    return true;
}

bool CheckFieldIssue(EditDocument& document, Span<const ObjectHandle> targets, PropertyPath path,
                     EditOrigin origin, CommandResult& result, EditChangeKind kind) noexcept {
    const EditQuery query{path.steps[0].fieldId, path, origin, kind};
    for (uint32 index = 0; index < targets.Size(); ++index) {
        if (const CommandIssue issue = document.FieldIssue(targets[index], query);
            issue != CommandIssue::None) {
            Reject(result, issue, index);
            document.NotifyEditRefused(issue);
            return false;
        }
    }

    return true;
}

bool CheckValueTargets(EditDocument& document, ObjectRegistry& registry,
                       const ObjectAccessContext& access, Span<const ObjectHandle> targets,
                       PropertyPath path, EditOrigin origin, CommandResult& result,
                       EditChangeKind kind) noexcept {
    return CheckTargets(document, registry, access, targets, result, PlacedTargets::Allow) &&
           (path.steps.IsEmpty() || CheckFieldIssue(document, targets, path, origin, result, kind));
}

bool CheckValueIssue(EditDocument& document, Span<const ObjectHandle> targets,
                     const FieldValue& value, CommandResult& result) noexcept {
    for (uint32 index = 0; index < targets.Size(); ++index) {
        if (const CommandIssue issue = document.ValueIssue(targets[index], value);
            issue != CommandIssue::None) {
            Reject(result, issue, index);
            document.NotifyEditRefused(issue);
            return false;
        }
    }

    return true;
}

// 기대 revision이 다르면 Conflict로 채우고 참이다(18.6절 8단계 — 대상별 지금 값).
bool CheckElement(ObjectRegistry& registry, const ObjectAccessContext& access,
                  Span<const ObjectHandle> targets, PropertyPath fieldPath, PropertyPath path,
                  CommandResult& result) noexcept {
    const PathStep& last = path.steps[path.steps.Size() - 1];
    for (uint32 index = 0; index < targets.Size() && last.selector != PathSelector::None; ++index) {
        if (last.selector == PathSelector::Index) {
            auto count = PathCount(registry, access, targets[index], fieldPath);
            if (!count) {
                Reject(result, CommandIssue::InvalidValue, index, count.Error());
                return false;
            }

            if (last.index >= count.Value()) {
                Reject(result, CommandIssue::InvalidValue, index, ErrorCode::InvalidArgument);
                return false;
            }

            continue;
        }

        auto present = PathContains(registry, access, targets[index], path);
        if (!present || !present.Value()) {
            Reject(result, CommandIssue::InvalidValue, index,
                   present ? ErrorCode::NotFound : present.Error());
            return false;
        }
    }

    return true;
}

bool CheckRevision(const CommandHeader& header, const EditDocument& document,
                   CommandResult& result) noexcept {
    if (header.expectedRevision == AnyRevision || header.expectedRevision == document.Revision()) {
        return false;
    }

    result.status = CommandStatus::Conflict;
    result.revision = document.Revision();
    return true;
}

bool CheckField(const EditDocument& document, ObjectRegistry& registry,
                const ObjectAccessContext& access, Allocator& allocator,
                Span<const ObjectHandle> targets, PropertyPath path, EditOrigin origin,
                CommandResult& result, Span<const Guid> editedTogether,
                EditChangeKind kind) noexcept {
    // 노출·ReadOnly는 대상마다 자기 스키마로 본다(파생 타입이 섞여도 같은 필드 ID는 같은 선언이다).
    PathFieldChain first;
    for (uint32 index = 0; index < targets.Size(); ++index) {
        PathFieldChain chain;
        if (auto resolved = ResolvePathFields(registry, access, targets[index], path, chain);
            !resolved) {
            Reject(result, CommandIssue::UnknownField, index, resolved.Error());
            return false;
        }

        for (usize step = 0; step < chain.count; ++step) {
            const FieldEditorMeta* meta = chain.fields[step]->editor;
            const bool readOnly =
                HasFlag(chain.effectiveFlags[step], FieldFlags::ReadOnly) && !chain.topSetter;
            const EditExposure exposure = meta != nullptr ? meta->exposure : EditExposure::None;
            // 함수 편집은 화면에 내놓지 않은 필드도 고친다(코드가 필드를 이름으로 고른다).
            const bool isExposed = exposure == EditExposure::Edit ||
                                   (exposure == EditExposure::None && !editedTogether.IsEmpty());
            if (!isExposed || readOnly) {
                Reject(result, CommandIssue::NotEditable, index);
                return false;
            }
        }

        if (index == 0) {
            first = Move(chain);
        }
    }

    auto refused = CanEditTargets(registry, access, targets, path, origin, kind);
    if (!refused) {
        Reject(result, TargetErrorIssue(refused.Error()), NoTargetIndex, refused.Error());
        return false;
    }

    if (refused.Value() != NoTargetIndex) {
        Reject(result, CommandIssue::NotEditable, refused.Value());
        return false;
    }

    for (uint32 index = 0; index < targets.Size(); ++index) {
        const EditScope scope = document.TargetScope(targets[index]);
        for (usize step = 0; step < first.count; ++step) {
            const FieldEditorMeta* meta = first.fields[step]->editor;
            if (meta != nullptr && !AllowsEditScope(meta->scope, scope)) {
                Reject(result, CommandIssue::WrongScope, index);
                return false;
            }
        }
    }

    // EnableIf는 마디마다 모든 대상에 함께 평가한다. False만 거부한다(Indeterminate·평가 실패는
    // 편집할 수 있다 — EditorMetadata 3.4절, UE EditConditionContext).
    Array<EditConditionOwner> owners(allocator);
    for (usize step = 0; step < first.count; ++step) {
        if (first.fields[step]->editor == nullptr) {
            continue;
        }

        const EditConditionProgram& program = first.fields[step]->editor->enableIf;
        if (program.ops.IsEmpty() || (step == 0 && ReadsAnyField(program, editedTogether))) {
            continue;
        }

        const PropertyPath prefix{Span<const PathStep>(path.steps.Data(), step), path.keys};
        owners.Clear();
        if (auto reserved = owners.TryReserve(targets.Size()); !reserved) {
            Fail(result, reserved.Error());
            return false;
        }

        for (const ObjectHandle target : targets) {
            (void)owners.TryPushBack(EditConditionOwner{PathTarget(target), prefix});
        }

        const EditConditionTarget condition{&registry,
                                            &access,
                                            &registry.Types(),
                                            &allocator,
                                            owners.View(),
                                            first.owners[step],
                                            first.fields[step]->id};
        auto enabled = EvaluateEditCondition(condition, program);
        if (enabled && enabled.Value() == EditConditionResult::False) {
            Reject(result, CommandIssue::Disabled);
            return false;
        }
    }

    return true;
}

// 경로 쓰기 검사(PathCheckWrite) 거부의 이유다(18.6절 6단계 형식 — ReadOnly·경로 thunk 없음·
// struct 통째 쓰기·검증 hook struct 안은 편집할 수 없음, 값 종류·enum·참조 타입은 형식, 그 밖의 값
// 거부는 값).
CommandIssue WriteCheckIssue(ErrorCode error, const PropertyPathFailure& failure) noexcept {
    switch (error) {
    case ErrorCode::TypeMismatch:
        return CommandIssue::TypeMismatch;
    case ErrorCode::Unsupported:
        switch (failure.reason) {
        case PropertyPathError::ReadOnly:
        case PropertyPathError::NoPathAccess:
        case PropertyPathError::AggregateValue:
        case PropertyPathError::InsideValidatedStruct:
            return CommandIssue::NotEditable;
        default:
            return CommandIssue::InvalidValue;
        }
    case ErrorCode::StaleHandle:
    case ErrorCode::Destroyed:
        return CommandIssue::StaleTarget;
    case ErrorCode::Busy:
        return CommandIssue::Busy;
    default:
        return CommandIssue::InvalidValue;
    }
}

} // namespace rocks::editor
