#include <EditorBackend/AssetEditing/AssetStructEditing.h>

#include "../GraphEditing/GraphNodeDocument.h"
#include "../GraphEditing/GraphNodeProxy.h"
#include "AssetStructRow.h"
#include "AssetStructWrite.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>

namespace rocks::editor {

namespace {

constexpr StringView StructResetTitle = "Reset to Default";

Result<void> StructCommandResult(const CommandResult& result) noexcept {
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    return Result<void>::Failure(result.error != ErrorCode::None ? result.error
                                                                 : ErrorCode::PermissionDenied);
}

// write의 바이트를 값으로 읽는다. 에셋을 고치기 전에 실패할 수 있는 일을 끝낸다.
Result<void> LoadStructWrite(Allocator& allocator, ObjectRegistry& registry,
                             const ObjectAccessContext& access,
                             detail::AssetStructWrite& write) noexcept {
    auto type = registry.Types().AcquireValueType(write.row.Type(), TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value().StructOps().swap == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto made = write.value.Emplace(Move(type.Value()), registry.ObjectAllocator()); !made) {
        return made;
    }

    return LoadStructRecord(allocator, registry, access, write.bytes.View(), write.value.Type(),
                            write.value.Data());
}

} // namespace

AssetStructEditing::AssetStructEditing(Allocator& allocator, EditDocuments& documents,
                                       EditCommands& commands) noexcept
    : allocator_(allocator), owners_(documents), commands_(commands), requested_(allocator),
      shown_(allocator), liveTitle_(allocator) {
}

AssetStructEditing::~AssetStructEditing() noexcept {
    Stop();
}

EditDocument* AssetStructEditing::Owner() const noexcept {
    return IsStarted() ? owners_.Find(owner_) : nullptr;
}

Result<void> AssetStructEditing::Start(DocumentId document) noexcept {
    if (IsStarted()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    EditDocument* const owner = owners_.Find(document);
    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const detail::GraphNodeProxy proxy{objects_, document_, documents_, proxyCommands_};
    auto started = proxy.Open(allocator_, owner->History().Registry(), owners_, document);
    if (started) {
        started = document_->History().AddListener(*this);
    }

    if (!started) {
        Stop();
        return started;
    }

    owner_ = document;
    seenRevision_ = owner->Revision();
    return started;
}

void AssetStructEditing::Stop() noexcept {
    // 끌던 값은 버린다.
    (void)CloseLive(Result<void>::Failure(ErrorCode::Cancelled));
    if (document_ != nullptr) {
        document_->History().RemoveListener(*this);
    }

    detail::GraphNodeProxy{objects_, document_, documents_, proxyCommands_}.Close();
    requested_.Clear();
    shown_.Clear();
    isPending_ = false;
}

Span<const ObjectHandle> AssetStructEditing::Targets() const noexcept {
    return IsStarted() ? document_->Objects() : Span<const ObjectHandle>();
}

Optional<AssetStructPlace> AssetStructEditing::FindPlace(ObjectHandle target) const noexcept {
    const Span<const ObjectHandle> targets = Targets();
    for (usize index = 0; index < targets.Size(); ++index) {
        if (targets[index] == target) {
            return Optional<AssetStructPlace>(shown_[index]);
        }
    }

    return {};
}

EditDocument& AssetStructEditing::Document() const noexcept {
    return *document_;
}

bool AssetStructEditing::IsShowing(Span<const AssetStructPlace> places) const noexcept {
    // 찾지 못한 줄이 있었으면 그사이 생겼을 수 있다.
    if (places.Size() != requested_.Size() || shown_.Size() != requested_.Size()) {
        return false;
    }

    for (usize index = 0; index < places.Size(); ++index) {
        if (!(places[index] == requested_[index])) {
            return false;
        }
    }

    return true;
}

Result<void> AssetStructEditing::Show(Span<const AssetStructPlace> places) noexcept {
    EditDocument* const owner = Owner();
    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsShowing(places)) {
        return Result<void>::Success();
    }

    Array<AssetStructPlace> requested(allocator_);
    if (auto copied = requested.TryAppend(places); !copied) {
        return copied;
    }

    ObjectRegistry& registry = owner->History().Registry();
    const ObjectAccessContext& access = owner->History().Access();
    Array<AssetStructPlace> shown(allocator_);
    Array<detail::GraphNodeValue> values(allocator_);
    // 값이 빌리는 바이트다. 미리 자리를 잡아 옮겨지지 않는다.
    Array<Array<uint8>> storage(allocator_);
    auto reserved = shown.TryReserve(places.Size());
    if (reserved) {
        reserved = values.TryReserve(places.Size());
    }

    if (reserved) {
        reserved = storage.TryReserve(places.Size());
    }

    if (!reserved) {
        return reserved;
    }

    for (const AssetStructPlace& place : places) {
        detail::AssetStructRow row;
        if (auto found = row.Find(registry, access, place); !found) {
            if (found.Error() == ErrorCode::NotFound) {
                continue;
            }

            return found;
        }

        detail::GraphNodeValue value;
        value.type = row.Type();
        value.hasDescription = false;
        if (!values.IsEmpty() && value.type != values[0].type) {
            continue;
        }

        Array<uint8> bytes(allocator_);
        if (auto saved = row.Save(registry, access, allocator_, bytes); !saved) {
            return saved;
        }

        (void)storage.TryPushBack(Move(bytes));
        value.properties = storage[storage.Size() - 1].View();
        (void)values.TryPushBack(value);
        (void)shown.TryPushBack(place);
    }

    if (auto replaced = document_->Replace(values.View()); !replaced) {
        return replaced;
    }

    requested_ = Move(requested);
    shown_ = Move(shown);
    ReadBaselines();
    seenRevision_ = owner->Revision();
    isPending_ = false;
    return Result<void>::Success();
}

void AssetStructEditing::ReadBaselines() noexcept {
    for (usize index = 0; index < shown_.Size(); ++index) {
        detail::GraphNodeDocument::Entry& entry = document_->Entries()[index];
        if (entry.baselineReady) {
            continue;
        }

        // 빈 Record는 기본값이다. 이름 칸에는 기준이 없다.
        const StringView keys[] = {shown_[index].keyField};
        auto read = document_->SetBaseline(entry, {});
        if (read) {
            read = document_->SetIdentity(entry, keys);
        }

        if (!read) {
            Log::Warning(LogEditorBackend, "The default of an asset row was not read ({Error})",
                         ErrorCodeName(read.Error()));
        }
    }
}

bool AssetStructEditing::HasPending() const noexcept {
    if (!IsStarted()) {
        return false;
    }

    const EditDocument* const owner = Owner();
    return isPending_ || document_->OpenDrags() != 0 ||
           (owner != nullptr && owner->Revision() != seenRevision_);
}

void AssetStructEditing::Flush() noexcept {
    EditDocument* const owner = Owner();
    if (owner == nullptr) {
        return;
    }

    if (document_->OpenDrags() != 0) {
        WriteLive();
        return;
    }

    if (!HasPending() || !document_->History().CheckIdle()) {
        return;
    }

    isPending_ = false;
    seenRevision_ = owner->Revision();
    ObjectRegistry& registry = owner->History().Registry();
    const ObjectAccessContext& access = owner->History().Access();
    bool isReloaded = false;
    for (usize index = 0; index < shown_.Size(); ++index) {
        detail::GraphNodeDocument::Entry& entry = document_->Entries()[index];
        detail::AssetStructRow row;
        Array<uint8> bytes(allocator_);
        auto read = row.Find(registry, access, shown_[index]);
        if (read) {
            read = row.Save(registry, access, allocator_, bytes);
        }

        detail::GraphNodeValue value;
        value.type = row.Type();
        value.hasDescription = false;
        value.properties = bytes.View();
        if (read && !entry.stale && detail::GraphNodeDocument::Matches(entry, value)) {
            continue;
        }

        if (read) {
            read = document_->Reload(entry, value);
        }

        if (read) {
            isReloaded = true;
        } else if (read.Error() != ErrorCode::NotFound && read.Error() != ErrorCode::StaleHandle &&
                   read.Error() != ErrorCode::Destroyed) {
            // 없어진 줄의 대리 객체는 다음 Show가 치운다.
            Log::Error(LogEditorBackend, "An asset row could not be read again ({Error})",
                       ErrorCodeName(read.Error()));
        }
    }

    ReadBaselines();
    if (!isReloaded) {
        return;
    }

    // 대리 기록은 바꾸기 전 값을 담고 있다.
    if (auto reset = document_->History().Reset(); !reset) {
        Log::Error(LogEditorBackend, "The edit history of the asset rows was not cleared ({Error})",
                   ErrorCodeName(reset.Error()));
    }

    document_->History().NoteUnrecorded();
}

void AssetStructEditing::MarkAllStale() noexcept {
    for (detail::GraphNodeDocument::Entry& entry : document_->Entries()) {
        entry.stale = true;
    }

    isPending_ = true;
}

bool AssetStructEditing::CollectWrites(Array<detail::AssetStructWrite>& out) noexcept {
    const Span<detail::GraphNodeDocument::Entry> entries = document_->Entries();
    for (usize index = 0; index < entries.Size(); ++index) {
        detail::AssetStructWrite write(allocator_);
        write.entry = index;
        String description(allocator_);
        auto saved = document_->Save(entries[index], write.bytes, description);
        if (saved &&
            detail::SameGraphNodeBytes(write.bytes.View(), entries[index].canonical.View())) {
            continue;
        }

        if (saved) {
            saved = out.TryPushBack(Move(write));
        }

        if (!saved) {
            Log::Error(LogEditorBackend, "An edited asset row could not be read ({Error})",
                       ErrorCodeName(saved.Error()));
            return false;
        }
    }

    return true;
}

Result<void> AssetStructEditing::WriteObject(Span<detail::AssetStructWrite> writes, usize first,
                                             StringView title) noexcept {
    EditDocument* const owner = Owner();
    ObjectRegistry& registry = owner->History().Registry();
    const ObjectAccessContext& access = owner->History().Access();
    const ObjectHandle targets[] = {shown_[writes[first].entry].object};
    const Guid field = writes[first].row.Field();
    const TypeId type = writes[first].row.ObjectType();
    const auto apply = [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
        ObjectFieldEdit edit(registry.ObjectAllocator());
        if (auto opened = edit.Open(registry, access, object, type, field); !opened) {
            return Result<bool>::Failure(opened.Error());
        }

        for (usize index = first; index < writes.Size(); ++index) {
            detail::AssetStructWrite& write = writes[index];
            if (shown_[write.entry].object != object || write.row.Field() != field) {
                continue;
            }

            void* const row = write.row.At(edit.Value());
            if (row == nullptr) {
                return Result<bool>::Failure(ErrorCode::NotFound);
            }

            write.value.Type().StructOps().swap(row, write.value.Data());
            write.isWritten = true;
        }

        const auto committed = edit.Commit();
        return committed ? Result<bool>::Success(true) : Result<bool>::Failure(committed.Error());
    };
    return StructCommandResult(commands_.EditFields(
        {.document = owner_, .transactionId = live_}, targets, Span<const Guid>(&field, 1),
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&apply](ObjectHandle object, uint32 index) noexcept { return apply(object, index); }),
        title));
}

Result<void> AssetStructEditing::WriteAll(Span<detail::AssetStructWrite> writes, StringView title,
                                          bool isLast) noexcept {
    EditDocument* const owner = Owner();
    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ObjectRegistry& registry = owner->History().Registry();
    const ObjectAccessContext& access = owner->History().Access();
    auto done = Result<void>::Success();
    for (detail::AssetStructWrite& write : writes) {
        done = write.row.Find(registry, access, shown_[write.entry]);
        if (done) {
            done = LoadStructWrite(allocator_, registry, access, write);
        }

        if (!done) {
            break;
        }
    }

    if (done && live_ == 0) {
        const CommandResult begun = commands_.BeginTransaction({.document = owner_}, title);
        done = StructCommandResult(begun);
        live_ = begun.IsSuccess() ? begun.transactionId : 0;
    }

    for (usize index = 0; done && index < writes.Size(); ++index) {
        if (!writes[index].isWritten) {
            done = WriteObject(writes, index, title);
        }
    }

    if (isLast || !done) {
        done = CloseLive(Move(done));
    }

    if (!done) {
        return done;
    }

    for (detail::AssetStructWrite& write : writes) {
        // 방금 쓴 값은 에셋과 대리 객체가 같다.
        detail::GraphNodeDocument::Entry& entry = document_->Entries()[write.entry];
        entry.stored.Clear();
        const auto copied = entry.stored.TryAppend(write.bytes.View());
        entry.stale = !copied;
        entry.canonical = Move(write.bytes);
    }

    seenRevision_ = owner->Revision();
    return done;
}

Result<void> AssetStructEditing::CloseLive(Result<void> done) noexcept {
    if (live_ == 0) {
        return done;
    }

    const bool isOpen = IsLiveOpen();
    const uint64 transaction = live_;
    live_ = 0;
    if (!isOpen) {
        // 문서를 닫는 쪽이 먼저 취소했다.
        return done ? Result<void>::Failure(ErrorCode::Cancelled) : Move(done);
    }

    CommandResult last;
    if (!done) {
        last.status = CommandStatus::Failed;
        last.error = done.Error();
    }

    return StructCommandResult(
        FinishCommandScope(commands_, owner_, transaction, last, "edit the asset rows"));
}

bool AssetStructEditing::IsLiveOpen() const noexcept {
    const EditDocument* const owner = Owner();
    return live_ != 0 && owner != nullptr && owner->History().OpenId() == live_;
}

void AssetStructEditing::WriteLive() noexcept {
    if (isLiveBlocked_) {
        return;
    }

    if (live_ != 0 && !IsLiveOpen()) {
        isLiveBlocked_ = true;
        return;
    }

    Array<detail::AssetStructWrite> writes(allocator_);
    if (!CollectWrites(writes)) {
        isLiveBlocked_ = true;
        return;
    }

    // 쓰지 못하면 놓을 때 다시 쓰고, 그때도 안 되면 알린다.
    if (!writes.IsEmpty() && !WriteAll(writes.View(), liveTitle_.View(), false)) {
        isLiveBlocked_ = true;
    }
}

void AssetStructEditing::WriteChanged(StringView title) noexcept {
    Array<detail::AssetStructWrite> writes(allocator_);
    auto done = CollectWrites(writes) ? Result<void>::Success()
                                      : Result<void>::Failure(ErrorCode::InvalidArgument);
    if (!done) {
        done = CloseLive(Move(done));
    } else if (!writes.IsEmpty() || live_ != 0) {
        done = WriteAll(writes.View(), title, true);
    }

    if (!done) {
        Log::Error(LogEditorBackend, "{Title} was not written to the asset ({Error})", title,
                   ErrorCodeName(done.Error()));
        MarkAllStale();
    }
}

void AssetStructEditing::OnTransactionEvent(const TransactionEvent& event) noexcept {
    switch (event.kind) {
    case TransactionEventKind::Started:
        isLiveBlocked_ = false;
        if (!liveTitle_.TryAssign(event.title)) {
            liveTitle_.Clear();
        }

        return;
    case TransactionEventKind::Canceled:
        if (live_ != 0) {
            // 취소한 끌기는 대리 값을 되돌렸다. 에셋도 되돌린다.
            (void)CloseLive(Result<void>::Failure(ErrorCode::Cancelled));
            MarkAllStale();
            return;
        }

        break;
    case TransactionEventKind::Finalized:
    case TransactionEventKind::UndoApplied:
    case TransactionEventKind::RedoApplied:
        break;
    default:
        return;
    }

    WriteChanged(event.title);
}

bool AssetStructEditing::Differs(ObjectHandle target, const PropertyPath& path) noexcept {
    const detail::GraphNodeDocument::Entry* const entry =
        IsStarted() ? document_->Find(target) : nullptr;
    if (entry == nullptr) {
        return false;
    }

    const auto differs = document_->Differs(*entry, path);
    if (!differs) {
        Log::Warning(LogEditorBackend,
                     "An asset row could not be compared with its default ({Error})",
                     ErrorCodeName(differs.Error()));
        return false;
    }

    return differs.Value();
}

Result<void> AssetStructEditing::Reset(Span<const ObjectHandle> targets,
                                       const PropertyPath& path) noexcept {
    if (Owner() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (document_->IsReadOnly()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    // 에셋 값에서 시작한다.
    Flush();
    if (HasPending() || live_ != 0 || !document_->History().CheckIdle()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Array<detail::AssetStructWrite> writes(allocator_);
    for (const ObjectHandle target : targets) {
        const detail::GraphNodeDocument::Entry* const entry = document_->Find(target);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const auto differs = document_->Differs(*entry, path);
        if (!differs) {
            return Result<void>::Failure(differs.Error());
        }

        if (!differs.Value()) {
            continue;
        }

        detail::AssetStructWrite write(allocator_);
        write.entry = static_cast<usize>(entry - document_->Entries().Data());
        auto added = document_->MakeReset(*entry, path, write.bytes);
        if (added) {
            added = writes.TryPushBack(Move(write));
        }

        if (!added) {
            return added;
        }
    }

    if (writes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto done = WriteAll(writes.View(), StructResetTitle, true);
    // 부른 쪽이 바로 값을 읽으므로 지금 맞춘다.
    MarkAllStale();
    Flush();
    return done;
}

} // namespace rocks::editor
