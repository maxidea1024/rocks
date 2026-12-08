#include <EditorBackend/Commands/EditCommands.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/EditCondition.h>
#include <Object/EditRanges.h>

namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(UE와 같은 뜻 — 18.6절 명령 표).
constexpr StringView SetPropertyTitle = "Set Property";
constexpr StringView SelectTitle = "Select";

CommandResult StartResult(const CommandHeader& header) noexcept {
    CommandResult result;
    result.requestId = header.requestId;
    return result;
}

void Reject(CommandResult& result, CommandIssue issue, uint32 target = NoTargetIndex,
            ErrorCode error = ErrorCode::None) noexcept {
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    result.targetIndex = target;
    result.error = error;
}

void Fail(CommandResult& result, ErrorCode error) noexcept {
    result.status = CommandStatus::Failed;
    result.error = error;
}

// 코어 편집 진입 거부(CheckEditEntry)의 이유다: 스레드·문맥은 WrongThread, 그 밖(묶음 게시 구간·
// 진행 중인 끌기·종료)은 Busy다.
CommandIssue EntryIssue(ErrorCode error) noexcept {
    return error == ErrorCode::WrongThread || error == ErrorCode::WrongContext
               ? CommandIssue::WrongThread
               : CommandIssue::Busy;
}

bool IsNumberKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Float32:
    case ValueKind::Float64:
        return true;
    default:
        return false;
    }
}

bool HasEditRange(const FieldEditorMeta& meta) noexcept {
    return meta.min.kind != EditNumber::Kind::None || meta.max.kind != EditNumber::Kind::None;
}

// 숫자 값의 칸을 복사한다(자르기용 — 숫자 종류만 부른다).
void CopyNumber(const FieldValue& from, FieldValue& to) noexcept {
    to.kind = from.kind;
    to.present = from.present;
    to.unsignedInteger = from.unsignedInteger;
    to.signedInteger = from.signedInteger;
    to.float32 = from.float32;
    to.float64 = from.float64;
}

// 경로 쓰기 검사(PathCheckWrite) 거부의 이유다(18.6절 6단계 형식 — ReadOnly·경로 thunk 없음은
// 편집할 수 없음, 값 종류·enum·참조 타입은 형식, 그 밖의 값 거부는 값).
CommandIssue WriteCheckIssue(ErrorCode error, const PropertyPathFailure& failure) noexcept {
    switch (error) {
    case ErrorCode::TypeMismatch:
        return CommandIssue::TypeMismatch;
    case ErrorCode::Unsupported:
        return failure.reason == PropertyPathError::ReadOnly ||
                       failure.reason == PropertyPathError::NoPathAccess
                   ? CommandIssue::NotEditable
                   : CommandIssue::InvalidValue;
    case ErrorCode::StaleHandle:
    case ErrorCode::Destroyed:
        return CommandIssue::StaleTarget;
    case ErrorCode::Busy:
        return CommandIssue::Busy;
    default:
        return CommandIssue::InvalidValue;
    }
}

// 명령이 연 범위를 닫는다(18.6절 범위 규칙): 쓴 것 없이 실패했고 깊이 0에서 연 범위면 Cancel,
// 아니면 End(쓴 것은 기록에 남는다).
void CloseScope(TransactionHistory& history, uint64 id, bool topLevel, bool discard) noexcept {
    if (discard && topLevel) {
        if (auto canceled = history.Cancel(id); !canceled) {
            Log::Warning(LogEditorBackend, "A command could not cancel its transaction ({Error})",
                         ErrorCodeName(canceled.Error()));
        }

        return;
    }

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

// 18.6절 6단계다(경로 마디마다 — 노출·ReadOnly·canEdit·편집 위치·EnableIf, 잎의 형식·범위).
// 사용자 출처 값을 잘랐으면 clamped에 두고 writeValue가 그것을 가리킨다.
bool CheckField(const EditDocument& document, ObjectRegistry& registry,
                const ObjectAccessContext& access, Allocator& allocator,
                Span<const ObjectHandle> targets, PropertyPath path, const FieldValue& value,
                CommandOrigin origin, FieldValue& clamped, const FieldValue*& writeValue,
                CommandResult& result) noexcept {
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
            if (meta == nullptr || meta->exposure != EditExposure::Edit || readOnly) {
                Reject(result, CommandIssue::NotEditable, index);
                return false;
            }
        }

        if (index == 0) {
            first = Move(chain);
        }
    }

    auto refused = CanEditTargets(registry, access, targets, path);
    if (!refused) {
        Reject(result, CommandIssue::NotEditable, NoTargetIndex, refused.Error());
        return false;
    }

    if (refused.Value() != NoTargetIndex) {
        Reject(result, CommandIssue::NotEditable, refused.Value());
        return false;
    }

    for (uint32 index = 0; index < targets.Size(); ++index) {
        const EditScope scope = document.TargetScope(targets[index]);
        for (usize step = 0; step < first.count; ++step) {
            const EditScope wanted = first.fields[step]->editor->scope;
            if (wanted != EditScope::Any && wanted != scope) {
                Reject(result, CommandIssue::WrongScope, index);
                return false;
            }
        }
    }

    // EnableIf는 마디마다 모든 대상에 함께 평가한다. False만 거부한다(Indeterminate·평가 실패는
    // 편집할 수 있다 — EditorMetadata 3.4절, UE EditConditionContext).
    Array<EditConditionOwner> owners(allocator);
    for (usize step = 0; step < first.count; ++step) {
        const EditConditionProgram& program = first.fields[step]->editor->enableIf;
        if (program.ops.IsEmpty()) {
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

    for (uint32 index = 0; index < targets.Size(); ++index) {
        PropertyPathFailure failure;
        if (auto valid = PathCheckWrite(registry, access, targets[index], path, value, &failure);
            !valid) {
            Reject(result, WriteCheckIssue(valid.Error(), failure), index, valid.Error());
            return false;
        }
    }

    // 범위: 사용자 출처는 자르고 알린다(EM-D4), 스크립트·원격은 그대로 쓴다(규칙 6).
    const FieldEditorMeta& leaf = *first.fields[first.count - 1]->editor;
    if (origin == CommandOrigin::User && IsNumberKind(value.kind) && value.present &&
        HasEditRange(leaf)) {
        CopyNumber(value, clamped);
        auto cut = ClampToEditRange(leaf, clamped);
        if (!cut) {
            Reject(result,
                   cut.Error() == ErrorCode::TypeMismatch ? CommandIssue::TypeMismatch
                                                          : CommandIssue::InvalidValue,
                   NoTargetIndex, cut.Error());
            return false;
        }

        if (cut.Value()) {
            result.clamped = true;
            writeValue = &clamped;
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

} // namespace

EditCommands::EditCommands(Allocator& allocator, EditDocuments& documents) noexcept
    : allocator_(allocator), documents_(documents) {
}

bool EditCommands::CheckDocument(const CommandHeader& header, bool mutates, EditDocument*& document,
                                 CommandResult& result) const noexcept {
    document = documents_.Find(header.document);
    if (document == nullptr) {
        Reject(result, CommandIssue::UnknownDocument);
        return false;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    if (auto entered = registry.CheckEditEntry(history.Access()); !entered) {
        Reject(result, EntryIssue(entered.Error()), NoTargetIndex, entered.Error());
        return false;
    }

    if (history.IsApplying() || registry.IsApplyingUndo()) {
        Reject(result, CommandIssue::Busy);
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

CommandResult EditCommands::BeginTransaction(const CommandHeader& header,
                                             StringView title) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, false, document, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    auto begun = document->History().Begin(title);
    if (!begun) {
        Fail(result, begun.Error());
    } else {
        result.transactionId = begun.Value();
    }

    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::EndTransaction(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, false, document, result)) {
        return result;
    }

    if (header.transactionId == 0) {
        Reject(result, CommandIssue::TransactionMismatch);
        return result;
    }

    if (auto ended = document->History().End(header.transactionId); !ended) {
        Fail(result, ended.Error());
    }

    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::CancelTransaction(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, false, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    // 바깥 Transaction 전체를 취소하므로 다른 쪽이 연 묶음 안의 범위는 취소하지 않는다.
    if (header.transactionId == 0 || history.Depth() != 1) {
        Reject(result, CommandIssue::TransactionMismatch);
        return result;
    }

    if (auto canceled = history.Cancel(header.transactionId); !canceled) {
        Fail(result, canceled.Error());
    }

    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::SetProperty(const CommandHeader& header,
                                        Span<const ObjectHandle> targets, PropertyPath path,
                                        const FieldValue& value,
                                        Array<FieldValue>* conflictValues) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, true, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    if (!CheckTargets(*document, registry, access, targets, result)) {
        return result;
    }

    if (path.steps.IsEmpty()) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    FieldValue clamped(allocator_);
    const FieldValue* writeValue = &value;
    if (!CheckField(*document, registry, access, allocator_, targets, path, value, header.origin,
                    clamped, writeValue, result)) {
        return result;
    }

    if (auto allowed = document->CheckEdit(targets, path, *writeValue); !allowed) {
        Reject(result, CommandIssue::DocumentRule, NoTargetIndex, allowed.Error());
        return result;
    }

    if (CheckRevision(header, *document, result)) {
        if (conflictValues != nullptr) {
            conflictValues->Clear();
            if (auto reserved = conflictValues->TryReserve(targets.Size()); reserved) {
                for (const ObjectHandle target : targets) {
                    FieldValue current(allocator_);
                    if (auto read = PathRead(registry, access, target, path, current); !read) {
                        Log::Warning(LogEditorBackend,
                                     "The current value of object #{Slot} for a conflict could "
                                     "not be read ({Error})",
                                     target.slot, ErrorCodeName(read.Error()));
                    }

                    (void)conflictValues->TryPushBack(Move(current));
                }
            }
        }

        return result;
    }

    const bool topLevel = history.Depth() == 0;
    auto begun = history.Begin(SetPropertyTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    auto edited = EditField(registry, access, targets, path, *writeValue, EditChangeKind::Committed,
                            ToEditOrigin(header.origin));
    bool wrote = false;
    if (!edited) {
        Fail(result, edited.Error());
    } else {
        result.outcome = edited.Value();
        wrote = result.outcome.written + result.outcome.partial > 0;
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    CloseScope(history, begun.Value(), topLevel, result.status == CommandStatus::Failed && !wrote);
    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::Undo(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, true, document, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    auto undone = document->History().Undo();
    if (!undone) {
        Fail(result, undone.Error());
    }

    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::Redo(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, true, document, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    auto redone = document->History().Redo();
    if (!redone) {
        Fail(result, redone.Error());
    }

    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::Select(const CommandHeader& header,
                                   const SelectionEdit& edit) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, false, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    const bool topLevel = history.Depth() == 0;
    auto begun = history.Begin(SelectTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    auto applied = document->Selection().Apply(edit);
    if (!applied && applied.Error() == ErrorCode::Busy) {
        Reject(result, CommandIssue::Busy, NoTargetIndex, applied.Error());
    } else if (!applied) {
        Fail(result, applied.Error());
    } else {
        result.selection = applied.Value();
    }

    // 거부면 선택이 그대로라 기록할 것이 없다(빈 범위는 End가 버린다).
    CloseScope(history, begun.Value(), topLevel, !applied);
    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
