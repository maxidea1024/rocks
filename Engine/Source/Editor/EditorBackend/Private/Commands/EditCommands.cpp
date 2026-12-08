#include <EditorBackend/Commands/EditCommands.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>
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

// Undo·Redo 가능 판정(TransactionAvailability) 거부의 이유다: 없음 NoHistory, 장벽 UndoBarrier,
// 그 밖(열린 Transaction·진행 중인 끌기·적용 중)은 Busy다.
CommandIssue AvailabilityIssue(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::NotFound:
        return CommandIssue::NoHistory;
    case ErrorCode::Unsupported:
        return CommandIssue::UndoBarrier;
    default:
        return CommandIssue::Busy;
    }
}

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

// 18.6절 6단계의 필드 몫이다(경로 마디마다 — 노출·ReadOnly·canEdit·편집 위치·EnableIf). 값은 보지
// 않는다(끌기 시작은 값 없이 본다 — CheckValue).
bool CheckField(const EditDocument& document, ObjectRegistry& registry,
                const ObjectAccessContext& access, Allocator& allocator,
                Span<const ObjectHandle> targets, PropertyPath path,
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

    return true;
}

// 18.6절 6단계의 값 몫이다(대상마다 경로 쓰기 검사 — 형식·참조 대상, 그 뒤 잎 필드 범위). 사용자
// 출처 값을 잘랐으면 clamped에 두고 writeValue가 그것을 가리킨다.
bool CheckValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                Span<const ObjectHandle> targets, PropertyPath path, const FieldValue& value,
                CommandOrigin origin, FieldValue& clamped, const FieldValue*& writeValue,
                CommandResult& result) noexcept {
    writeValue = &value;
    for (uint32 index = 0; index < targets.Size(); ++index) {
        PropertyPathFailure failure;
        if (auto valid = PathCheckWrite(registry, access, targets[index], path, value, &failure);
            !valid) {
            Reject(result, WriteCheckIssue(valid.Error(), failure), index, valid.Error());
            return false;
        }
    }

    // 범위: 사용자 출처는 자르고 알린다(EM-D4), 스크립트·원격은 그대로 쓴다(규칙 6).
    if (origin != CommandOrigin::User || !IsNumberKind(value.kind) || !value.present) {
        return true;
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry, access, targets[0], path, chain); !resolved) {
        Reject(result, CommandIssue::UnknownField, 0, resolved.Error());
        return false;
    }

    const FieldEditorMeta* leaf = chain.fields[chain.count - 1]->editor;
    if (leaf == nullptr || !HasEditRange(*leaf)) {
        return true;
    }

    CopyNumber(value, clamped);
    auto cut = ClampToEditRange(*leaf, clamped);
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

    return true;
}

// 끌기 갱신 하나의 쓰기 문맥이다(대상마다 PathWrite — setter 경유).
struct DragWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PropertyPath path;
    const FieldValue& value;
};

EditWrite WriteDragValue(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<DragWrite*>(user);
    if (auto written = PathWrite(write.registry, write.access, object, write.path, write.value);
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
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

// 진행 중인 끌기다. 대상·경로는 복사해 두고(InteractiveEdit가 끝까지 view를 쥔다) 이동하지
// 않는다(UniquePtr). edit가 token보다 먼저 소멸한다(끝나지 않은 끌기는 되돌린 뒤 범위가 닫힌다).
struct EditCommands::Drag {
    explicit Drag(Allocator& allocator) noexcept
        : targets(allocator), steps(allocator), keys(allocator), keyBytes(allocator) {
    }

    // path를 복사한다(key wire는 keyBytes 안을 가리키게 다시 잇는다).
    Result<void> CopyPath(PropertyPath path) noexcept {
        usize bytes = 0;
        for (const PathKey& key : path.keys) {
            bytes += key.wire.Size();
        }

        if (auto reserved = steps.TryReserve(path.steps.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = keys.TryReserve(path.keys.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = keyBytes.TryReserve(bytes); !reserved) {
            return reserved;
        }

        (void)steps.TryAppend(path.steps);
        for (const PathKey& key : path.keys) {
            const usize offset = keyBytes.Size();
            (void)keyBytes.TryAppend(key.wire);
            (void)keys.TryPushBack(PathKey{key.kind, {}});
            keys[keys.Size() - 1].wire =
                Span<const uint8>(keyBytes.Data() + offset, key.wire.Size());
        }

        return Result<void>::Success();
    }

    PropertyPath Path() const noexcept {
        return PropertyPath{steps.View(), keys.View()};
    }

    EditDocument* document = nullptr;
    DocumentId documentId{};
    CommandOrigin origin = CommandOrigin::User;
    Array<ObjectHandle> targets;
    Array<PathStep> steps;
    Array<PathKey> keys;
    Array<uint8> keyBytes;
    EditItem item{};
    TransactionToken token;
    InteractiveEdit edit;
};

EditCommands::EditCommands(Allocator& allocator, EditDocuments& documents) noexcept
    : allocator_(allocator), documents_(documents), drags_(allocator) {
}

EditCommands::~EditCommands() {
    for (UniquePtr<Drag>& drag : drags_) {
        Log::Warning(LogEditorBackend,
                     "An interactive edit was not finished before the edit commands were "
                     "destroyed; it is cancelled");
        if (auto canceled = drag->edit.Cancel(); !canceled) {
            Log::Warning(LogEditorBackend,
                         "The unfinished interactive edit could not be "
                         "cancelled ({Error})",
                         ErrorCodeName(canceled.Error()));
        }

        (void)drag->token.End();
    }
}

bool EditCommands::CheckDocument(const CommandHeader& header, bool mutates, EditDocument*& document,
                                 CommandResult& result, bool allowInteractive) const noexcept {
    document = documents_.Find(header.document);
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
    if (!CheckField(*document, registry, access, allocator_, targets, path, result) ||
        !CheckValue(registry, access, targets, path, value, header.origin, clamped, writeValue,
                    result)) {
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

    auto begun = history.Begin(SetPropertyTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    auto edited = EditField(registry, access, targets, path, *writeValue, EditChangeKind::Committed,
                            ToEditOrigin(header.origin));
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

CommandResult EditCommands::Undo(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, true, document, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    if (const TransactionAvailability available = document->History().CanUndo();
        !available.allowed) {
        Reject(result, AvailabilityIssue(available.error), NoTargetIndex, available.error);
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

    if (const TransactionAvailability available = document->History().CanRedo();
        !available.allowed) {
        Reject(result, AvailabilityIssue(available.error), NoTargetIndex, available.error);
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

    // 문서의 선택 진입 거부는 범위를 열기 전에 거른다(거부가 Transaction 통지를 내지 않게).
    if (auto entry = document->CheckSelectionEntry(); !entry) {
        Reject(result, EntryIssue(entry.Error()), NoTargetIndex, entry.Error());
        return result;
    }

    TransactionHistory& history = document->History();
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
    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

EditCommands::Drag* EditCommands::FindDrag(const CommandHeader& header,
                                           CommandResult& result) const noexcept {
    for (const UniquePtr<Drag>& drag : drags_) {
        if (drag->documentId == header.document && drag->token.Id() == header.transactionId) {
            return drag.Get();
        }
    }

    Reject(result, CommandIssue::TransactionMismatch);
    return nullptr;
}

void EditCommands::RemoveDrag(const Drag* drag) noexcept {
    for (usize index = 0; index < drags_.Size(); ++index) {
        if (drags_[index].Get() == drag) {
            (void)drags_.TryRemoveAt(index, 1);
            return;
        }
    }
}

CommandResult EditCommands::BeginInteractive(const CommandHeader& header,
                                             Span<const ObjectHandle> targets,
                                             PropertyPath path) noexcept {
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

    if (!CheckField(*document, registry, access, allocator_, targets, path, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    auto made = UniquePtr<Drag>::TryMake(allocator_, allocator_);
    if (!made) {
        Fail(result, made.Error());
        return result;
    }

    Drag& drag = *made.Value();
    drag.document = document;
    drag.documentId = header.document;
    drag.origin = header.origin;
    Result<void> prepared = drag.targets.TryAppend(targets);
    if (prepared) {
        prepared = drag.CopyPath(path);
    }

    if (prepared) {
        prepared = drags_.TryReserve(drags_.Size() + 1);
    }

    if (!prepared) {
        Fail(result, prepared.Error());
        return result;
    }

    drag.item = EditItem{drag.Path(), EditChangeKind::Interactive};
    auto token = history.BeginToken(SetPropertyTitle);
    if (!token) {
        Fail(result, token.Error());
        result.revision = document->Revision();
        return result;
    }

    drag.token = Move(token.Value());
    const EditRequest request{drag.targets.View(), Span<const EditItem>(&drag.item, 1),
                              ToEditOrigin(header.origin)};
    auto begun = InteractiveEdit::Begin(registry, access, request);
    if (!begun) {
        Fail(result, begun.Error());
        // 아무것도 쓰지 않았다 — End가 빈 범위를 버린다(18.6절 범위 규칙).
        if (auto ended = drag.token.End(); !ended) {
            Log::Warning(LogEditorBackend,
                         "An interactive edit could not end its transaction ({Error})",
                         ErrorCodeName(ended.Error()));
        }

        result.revision = document->Revision();
        return result;
    }

    drag.edit = Move(begun.Value());
    result.transactionId = drag.token.Id();
    (void)drags_.TryPushBack(Move(made.Value()));
    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::StepInteractive(const CommandHeader& header, const FieldValue& value,
                                            bool commit) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, true, document, result, true)) {
        return result;
    }

    Drag* drag = FindDrag(header, result);
    if (drag == nullptr) {
        return result;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    FieldValue clamped(allocator_);
    const FieldValue* writeValue = &value;
    if (!CheckValue(registry, access, drag->targets.View(), drag->Path(), value, drag->origin,
                    clamped, writeValue, result)) {
        return result;
    }

    if (auto allowed = document->CheckEdit(drag->targets.View(), drag->Path(), *writeValue);
        !allowed) {
        Reject(result, CommandIssue::DocumentRule, NoTargetIndex, allowed.Error());
        return result;
    }

    DragWrite write{registry, access, drag->Path(), *writeValue};
    auto stepped = commit ? drag->edit.Commit(&WriteDragValue, &write)
                          : drag->edit.Update(&WriteDragValue, &write);
    if (!stepped) {
        Fail(result, stepped.Error());
    } else {
        result.outcome = stepped.Value();
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    // Commit이 끝냈으면(실패해도 끝난 편집이면) 범위를 닫는다 — 쓴 것은 기록에 남는다.
    if (commit && !drag->edit.IsActive()) {
        if (auto ended = drag->token.End(); !ended) {
            Log::Warning(LogEditorBackend,
                         "An interactive edit could not end its transaction ({Error})",
                         ErrorCodeName(ended.Error()));
        }

        RemoveDrag(drag);
    }

    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::UpdateInteractive(const CommandHeader& header,
                                              const FieldValue& value) noexcept {
    return StepInteractive(header, value, false);
}

CommandResult EditCommands::CommitInteractive(const CommandHeader& header,
                                              const FieldValue& value) noexcept {
    return StepInteractive(header, value, true);
}

CommandResult EditCommands::CancelInteractive(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(header, true, document, result, true)) {
        return result;
    }

    Drag* drag = FindDrag(header, result);
    if (drag == nullptr) {
        return result;
    }

    // 시작 값으로 되돌리고(기록 없음) 범위는 End로 닫는다(Cancel은 바깥 묶음 전체를 되돌린다).
    if (auto canceled = drag->edit.Cancel(); !canceled) {
        Fail(result, canceled.Error());
    }

    if (auto ended = drag->token.End(); !ended) {
        Log::Warning(LogEditorBackend,
                     "A cancelled interactive edit could not end its transaction ({Error})",
                     ErrorCodeName(ended.Error()));
    }

    RemoveDrag(drag);
    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
