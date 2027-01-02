#include <EditorBackend/Commands/EditCommands.h>

#include "../InlineObjects/InlineObjectFields.h"
#include "../InlineObjects/InlineObjectSweep.h"
#include "../WorldEditing/MobilityEdit.h"
#include "CommandValidation.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>
#include <Object/EditRanges.h>

namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(UE와 같은 뜻 — 18.6절 명령 표).
constexpr StringView SetPropertyTitle = "Set Property";
constexpr StringView SelectTitle = "Select";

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

// 18.6절 6단계의 값 몫이다(대상마다 경로 쓰기 검사 — 형식·참조 대상, 그 뒤 경로 필드들의
// 범위). 사용자 출처 값을 잘랐으면 clamped에 두고 writeValue가 그것을 가리킨다.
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

    // struct 필드의 범위는 안의 모든 숫자에 적용된다(벡터 성분·PerPlatform 값). 바깥부터 차례로
    // 자른다(EditorMetadata 2.3절 5 — Inspector 숫자 칸의 범위도 같은 필드들에서 온다).
    CopyNumber(value, clamped);
    for (usize index = 0; index < chain.count; ++index) {
        const FieldEditorMeta* meta = chain.fields[index]->editor;
        if (meta == nullptr || !HasEditRange(*meta)) {
            continue;
        }

        auto cut = ClampToEditRange(*meta, clamped);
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

// 안쪽 객체 필드에 직접 쓸 값을 본다. null이거나 대상 안에 있는 객체만 받는다. 다른 객체의 것을
// 함께 가리키면 한쪽에서 지울 때 다른 쪽이 잃는다(Docs/Design/RocksStrata/64-InlineObjects.ko.md
// IO-D9).
bool CheckInlineValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                      Span<const ObjectHandle> targets, PropertyPath path, const FieldValue& value,
                      CommandResult& result) noexcept {
    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry, access, targets[0], path, chain); !resolved) {
        Reject(result, CommandIssue::UnknownField, 0, resolved.Error());
        return false;
    }

    if (!detail::IsInlineObjectField(*chain.fields[chain.count - 1]) || value.reference.IsNull()) {
        return true;
    }

    auto outer = registry.GetOuter(access, value.reference);
    for (uint32 index = 0; index < targets.Size(); ++index) {
        if (!outer || outer.Value() != targets[index]) {
            Reject(result, CommandIssue::InvalidValue, index,
                   outer ? ErrorCode::InvalidArgument : outer.Error());
            return false;
        }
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

} // namespace

// 진행 중인 끌기다. 대상·경로는 복사해 두고(InteractiveEdit가 끝까지 view를 쥔다) 이동하지
// 않는다(UniquePtr). edit가 token보다 먼저 소멸한다(끝나지 않은 끌기는 되돌린 뒤 범위가 닫힌다).
struct EditCommands::Drag {
    explicit Drag(Allocator& allocator) noexcept
        : targets(allocator), steps(allocator), keys(allocator), keyBytes(allocator) {
    }

    ~Drag() {
        if (counted) {
            document->AdjustOpenDrags(-1);
        }
    }

    Drag(const Drag&) = delete;
    Drag& operator=(const Drag&) = delete;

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
    // document의 끝나지 않은 끌기 수에 들었다(소멸 때 뺀다).
    bool counted = false;
    // 갱신·취소가 hook·관찰자를 부르는 중이다(같은 끌기의 재진입 Busy — 콜백 안에서 끌기를 지우지
    // 않게).
    bool stepping = false;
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

CommandResult EditCommands::BeginTransaction(const CommandHeader& header,
                                             StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, false, document, result) ||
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
    DocumentEntry document;
    if (!CheckDocument(documents_, header, false, document, result)) {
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
    DocumentEntry document;
    if (!CheckDocument(documents_, header, false, document, result)) {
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
                                        const FieldValue& value, Array<FieldValue>* conflictValues,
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
                           result)) {
        return result;
    }

    if (path.steps.IsEmpty()) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    FieldValue clamped(allocator_);
    const FieldValue* writeValue = &value;
    if (!CheckField(*document, registry, access, allocator_, targets, path,
                    ToEditOrigin(header.origin), result) ||
        !CheckValue(registry, access, targets, path, value, header.origin, clamped, writeValue,
                    result) ||
        !CheckInlineValue(registry, access, targets, path, value, result)) {
        return result;
    }

    if (!CheckValueIssue(*document, targets, *writeValue, result)) {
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

    detail::InlineObjectSweep sweep(allocator_, *document);
    if (auto prepared = sweep.Prepare(targets, Span<const Guid>(&path.steps[0].fieldId, 1));
        !prepared) {
        Fail(result, prepared.Error());
        return result;
    }

    // 컴포넌트의 Mobility는 부모와 자식의 것도 함께 맞춘다.
    detail::MobilityEdit mobility(allocator_, *document, ToEditOrigin(header.origin));
    if (!mobility.Prepare(targets, path, *writeValue, result)) {
        return result;
    }

    const bool nested = history.IsOpen();
    const StringView scopeTitle = title.IsEmpty() ? SetPropertyTitle : title;
    auto begun = history.Begin(scopeTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    if (mobility.IsActive()) {
        mobility.Apply(path, *writeValue, result);
        if (!result.IsSuccess() && !nested) {
            (void)CancelFailedEdit(history, begun.Value(), scopeTitle);
        } else {
            CloseScope(history, begun.Value());
        }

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

    detail::CloseInlineEdit(sweep, history, begun.Value(), nested, scopeTitle, result);
    result.revision = document->Revision();
    return result;
}

namespace {

// 적용 결과의 쓴 뒤 실패를 명령 결과로 알린다(18.5절 — 적용이 실패하면 Failed, 18.9절 "쓴 뒤
// 실패"): 구조 단계 실패는 그 오류, 대상별 실패는 첫 오류, 되살린 객체의 native 편집 데이터 실패는
// 그 첫 오류다(40장 40.6절 3). 객체별 수는 outcome에 싣는다.
void ReportApplied(const TransactionOutcome& applied, CommandResult& result) noexcept {
    result.outcome = applied.objects;
    if (applied.structuralFailed != 0) {
        Fail(result, applied.structuralError);
    } else if (applied.objects.failed != 0) {
        Fail(result, applied.objects.firstError);
    } else if (applied.nativeDataFailed != 0) {
        Fail(result, applied.nativeDataError);
    }
}

} // namespace

CommandResult EditCommands::Undo(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result) ||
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
    } else {
        ReportApplied(undone.Value(), result);
    }

    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::Redo(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result) ||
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
    } else {
        ReportApplied(redone.Value(), result);
    }

    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::Reverse(const CommandHeader& header, Span<const uint64> transactions,
                                    const ReversalFilter& filter, StringView title,
                                    ReversalOutcome* outcome) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    auto reversed = document->History().Reverse(transactions, filter, title);
    if (!reversed) {
        Fail(result, reversed.Error());
    } else {
        ReportApplied(reversed.Value().applied, result);
        result.transactionId = reversed.Value().transaction;
        if (outcome != nullptr) {
            *outcome = reversed.Value();
        }
    }

    result.revision = document->Revision();
    return result;
}

namespace {

// 고를 수 없어 넣지 않은 handle이 있으면 한 번 알린다(41장 41.5절 1 — 거르기는 SelectionSet 관문).
void WarnUnselectable(const SelectionOutcome& outcome) noexcept {
    if (outcome.unselectable != 0) {
        Log::Warning(LogEditorBackend,
                     "{Count} objects cannot be selected (world settings or generated actors)",
                     outcome.unselectable);
    }
}

} // namespace

CommandResult EditCommands::Select(const CommandHeader& header, const SelectionEdit& edit,
                                   StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, false, document, result)) {
        return result;
    }

    // 문서의 선택 진입 거부는 범위를 열기 전에 거른다(거부가 Transaction 통지를 내지 않게).
    if (auto entry = document->CheckSelectionEntry(); !entry) {
        Reject(result, EntryIssue(entry.Error()), NoTargetIndex, entry.Error());
        return result;
    }

    // 바뀌지 않는 선택은 범위를 열지 않는다(Transaction 통지 없음 — 18.6절 명령 표).
    SelectionOutcome unchanged;
    auto changes = document->Selection().WouldChange(edit, &unchanged, &selectionFilter_);
    if (!changes) {
        Fail(result, changes.Error());
        result.revision = document->Revision();
        return result;
    }

    if (!changes.Value()) {
        result.selection = unchanged;
        WarnUnselectable(unchanged);
        result.revision = document->Revision();
        return result;
    }

    TransactionHistory& history = document->History();
    auto begun = history.Begin(title.IsEmpty() ? SelectTitle : title);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    auto applied = document->Selection().Apply(edit, &selectionFilter_);
    if (!applied && applied.Error() == ErrorCode::Busy) {
        Reject(result, CommandIssue::Busy, NoTargetIndex, applied.Error());
    } else if (!applied) {
        Fail(result, applied.Error());
    } else {
        result.selection = applied.Value();
        WarnUnselectable(applied.Value());
    }

    // 거부면 선택이 그대로라 기록할 것이 없다(빈 범위는 End가 버린다).
    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

void EditCommands::SetSelectionFilter(SelectionFilter&& filter) noexcept {
    selectionFilter_ = Move(filter);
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

Result<usize> EditCommands::CancelDocumentDrags(DocumentId document) noexcept {
    // 바꾸기 전에 모두 본다: 어느 끌기라도 hook·관찰자 안이거나 그 문서 기록부가 End를 받을 수 없는
    // 자리(적용 중·추적기 콜백·기록 통지 — CancelInteractive의 진입 검사와 같다)면 Busy다. 그렇지
    // 않으면 토큰을 소모한 뒤 End가 실패해 열린 Transaction이 남는다(ST4e2b1 리뷰 권장 2).
    for (const UniquePtr<Drag>& drag : drags_) {
        if (drag->stepping) {
            return Result<usize>::Failure(ErrorCode::Busy);
        }

        if (drag->documentId == document) {
            if (auto entered = drag->document->History().CheckCommandEntry(true); !entered) {
                return Result<usize>::Failure(entered.Error());
            }
        }
    }

    // 되돌리기도 문서를 고치는 일이다.
    DocumentEntry entry;
    for (const UniquePtr<Drag>& drag : drags_) {
        if (drag->documentId == document) {
            if (auto entered = entry.Enter(*drag->document); !entered) {
                return Result<usize>::Failure(entered.Error());
            }

            break;
        }
    }

    usize canceled = 0;
    // 회차마다 그 문서의 마지막 끌기를 다시 찾고 포인터로 지운다(취소의 hook·관찰자가 다른 끌기를
    // 지워 칸이 당겨질 수 있다 — ST4e2b1 리뷰 권장 1).
    for (;;) {
        Drag* found = nullptr;
        for (usize index = drags_.Size(); index > 0; --index) {
            if (drags_[index - 1]->documentId == document) {
                found = drags_[index - 1].Get();
                break;
            }
        }

        if (found == nullptr) {
            break;
        }

        Drag& drag = *found;
        drag.stepping = true;
        auto reverted = drag.edit.Cancel();
        drag.stepping = false;
        if (!reverted) {
            Log::Warning(LogEditorBackend,
                         "An interactive edit of a closing document could not be cancelled "
                         "({Error}); the drag value may remain",
                         ErrorCodeName(reverted.Error()));
        }

        if (auto ended = drag.token.End(); !ended) {
            Log::Warning(LogEditorBackend,
                         "A cancelled interactive edit could not end its transaction ({Error})",
                         ErrorCodeName(ended.Error()));
        }

        RemoveDrag(&drag);
        ++canceled;
    }

    return Result<usize>::Success(canceled);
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
                           result)) {
        return result;
    }

    if (path.steps.IsEmpty()) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    if (!CheckField(*document, registry, access, allocator_, targets, path,
                    ToEditOrigin(header.origin), result)) {
        return result;
    }

    // 안쪽 객체의 참조는 값을 끌지 않는다(SetInlineObject가 만들고 지운다).
    PathFieldChain chain;
    auto resolved = ResolvePathFields(registry, access, targets[0], path, chain);
    if (!resolved || detail::IsInlineObjectField(*chain.fields[chain.count - 1])) {
        Reject(result, resolved ? CommandIssue::NotEditable : CommandIssue::UnknownField,
               resolved ? NoTargetIndex : 0, resolved ? ErrorCode::Unsupported : resolved.Error());
        return result;
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    auto made = UniquePtr<Drag>::TryMake(allocator_, allocator_);
    if (!made) {
        Fail(result, made.Error());
        return result;
    }

    Drag& drag = *made.Value();
    drag.document = document.Get();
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
    auto token = history.BeginToken(title.IsEmpty() ? SetPropertyTitle : title);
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
    document->AdjustOpenDrags(1);
    drag.counted = true;
    result.transactionId = drag.token.Id();
    (void)drags_.TryPushBack(Move(made.Value()));
    result.revision = document->Revision();
    return result;
}

CommandResult EditCommands::StepInteractive(const CommandHeader& header, const FieldValue& value,
                                            bool commit) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result, true)) {
        return result;
    }

    Drag* drag = FindDrag(header, result);
    if (drag == nullptr) {
        return result;
    }

    if (drag->stepping) {
        Reject(result, CommandIssue::Busy);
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

    if (!CheckValueIssue(*document, drag->targets.View(), *writeValue, result)) {
        return result;
    }

    if (auto allowed = document->CheckEdit(drag->targets.View(), drag->Path(), *writeValue);
        !allowed) {
        Reject(result, CommandIssue::DocumentRule, NoTargetIndex, allowed.Error());
        return result;
    }

    DragWrite write{registry, access, drag->Path(), *writeValue};
    drag->stepping = true;
    auto stepped = commit ? drag->edit.Commit(&WriteDragValue, &write)
                          : drag->edit.Update(&WriteDragValue, &write);
    drag->stepping = false;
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
    DocumentEntry document;
    // 시작 값으로 되돌리기라 끌기 중 읽기 전용이 된 문서에서도 받는다(CancelDocumentDrags와 같다 —
    // ST4e2b2 리뷰 참고 3).
    if (!CheckDocument(documents_, header, false, document, result, true)) {
        return result;
    }

    Drag* drag = FindDrag(header, result);
    if (drag == nullptr) {
        return result;
    }

    if (drag->stepping) {
        Reject(result, CommandIssue::Busy);
        return result;
    }

    // 시작 값으로 되돌리고(기록 없음) 범위는 End로 닫는다(Cancel은 바깥 묶음 전체를 되돌린다).
    drag->stepping = true;
    auto canceled = drag->edit.Cancel();
    drag->stepping = false;
    if (!canceled) {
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
