#include "AssetIndexCopyEntry.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Move.h>

// 색인 스냅숏 복사와 내용 해시 돌려주기다(Docs/Design/AssetSystem 22.4.2절 4 AS5f1).
namespace rocks {

// 항목 하나를 깊게 복사한다(문자열·배열 — to는 allocator로 만든 빈 항목). AssetIndexEntry에 칸을
// 더하면 여기와 캐시 항목 복사(AssetIndex.cpp IndexCached — path·key는 다시 만들고 크기·시각은
// 지금 값)를 함께 고친다.
Result<void> asset_index_detail::CopyIndexEntry(Allocator& allocator, const AssetIndexEntry& from,
                                                AssetIndexEntry& to) noexcept {
    to.id = from.id;
    to.mount = from.mount;
    to.type = from.type;
    to.fingerprint = from.fingerprint;
    to.fileBytes = from.fileBytes;
    to.modifiedTicks = from.modifiedTicks;
    to.readOnly = from.readOnly;
    to.derived = from.derived;
    to.contentHash = from.contentHash;
    to.contentHashBytes = from.contentHashBytes;
    to.contentHashTicks = from.contentHashTicks;
    to.hasContentHash = from.hasContentHash;
    to.duplicateId = from.duplicateId;
    to.duplicatePath = from.duplicatePath;
    to.copyOf = from.copyOf;
    to.copyUse = from.copyUse;
    to.importRecord.present = from.importRecord.present;
    to.importRecord.unreadable = from.importRecord.unreadable;
    to.importRecord.owner = from.importRecord.owner;
    to.importRecord.importerId = from.importRecord.importerId;
    to.importRecord.importerVersion = from.importRecord.importerVersion;
    to.importRecord.generated = from.importRecord.generated;
    Result<void> step = to.path.TryAssign(from.path.View());
    if (step) {
        step = to.key.TryAssign(from.key.View());
    }

    if (step) {
        step = to.fileName.TryAssign(from.fileName.View());
    }

    if (step) {
        step = to.dependencies.TryAppend(from.dependencies.View());
    }

    if (step) {
        step = to.exportTypes.TryAppend(from.exportTypes.View());
    }

    if (step) {
        step = to.importRecord.importerName.TryAssign(from.importRecord.importerName.View());
    }

    if (step) {
        step = to.importRecord.outputs.TryAppend(from.importRecord.outputs.View());
    }

    if (step) {
        step = to.tags.TryReserve(from.tags.Size());
    }

    for (usize at = 0; step && at < from.tags.Size(); ++at) {
        PackageTag tag(allocator);
        step = tag.key.TryAssign(from.tags[at].key.View());
        if (step) {
            step = tag.value.TryAssign(from.tags[at].value.View());
        }

        if (step) {
            (void)to.tags.TryPushBack(Move(tag));
        }
    }

    return step;
}

namespace {

Result<void> CopySnapshotDiagnostic(const AssetIndexDiagnostic& from,
                                    AssetIndexDiagnostic& to) noexcept {
    to.code = from.code;
    to.error = from.error;
    to.mount = from.mount;
    to.relatedMount = from.relatedMount;
    to.asset = from.asset;
    to.pathError = from.pathError;
    to.section = from.section;
    to.detail = from.detail;
    to.relatedAsset = from.relatedAsset;
    Result<void> step = to.fileName.TryAssign(from.fileName.View());
    if (step) {
        step = to.related.TryAssign(from.related.View());
    }

    return step;
}

Result<void> CopySnapshotFolder(const AssetIndexFolder& from, AssetIndexFolder& to) noexcept {
    to.mount = from.mount;
    Result<void> step = to.path.TryAssign(from.path.View());
    if (step) {
        step = to.key.TryAssign(from.key.View());
    }

    if (step) {
        step = to.relative.TryAssign(from.relative.View());
    }

    return step;
}

// id의 하나뿐인 항목이다(없거나 같은 id가 둘 이상이면 null).
const AssetIndexEntry* SoleSnapshotEntry(const AssetIndex& index, AssetId id) noexcept {
    auto found = index.FindById(id);
    return found ? found.Value() : nullptr;
}

} // namespace

Result<void> AssetIndex::CopyTo(AssetIndex& out) const noexcept {
    if (&out == this) {
        return Result<void>::Success();
    }

    if (out.layout_ != layout_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *out.allocator_;
    Array<AssetIndexEntry> entries(allocator);
    if (auto reserved = entries.TryReserve(entries_.Size()); !reserved) {
        return reserved;
    }

    for (const AssetIndexEntry& from : entries_) {
        AssetIndexEntry entry(allocator);
        if (auto copied = asset_index_detail::CopyIndexEntry(allocator, from, entry); !copied) {
            return copied;
        }

        (void)entries.TryPushBack(Move(entry));
    }

    Array<AssetIndexDiagnostic> diagnostics(allocator);
    if (auto reserved = diagnostics.TryReserve(diagnostics_.Size()); !reserved) {
        return reserved;
    }

    for (const AssetIndexDiagnostic& from : diagnostics_) {
        AssetIndexDiagnostic diagnostic(allocator);
        if (auto copied = CopySnapshotDiagnostic(from, diagnostic); !copied) {
            return copied;
        }

        (void)diagnostics.TryPushBack(Move(diagnostic));
    }

    Array<AssetIndexFolder> folders(allocator);
    if (auto reserved = folders.TryReserve(folders_.Size()); !reserved) {
        return reserved;
    }

    for (const AssetIndexFolder& from : folders_) {
        AssetIndexFolder folder(allocator);
        if (auto copied = CopySnapshotFolder(from, folder); !copied) {
            return copied;
        }

        (void)folders.TryPushBack(Move(folder));
    }

    Array<usize> byId(allocator);
    if (auto appended = byId.TryAppend(byId_.View()); !appended) {
        return appended;
    }

    Array<usize> byOwner(allocator);
    if (auto appended = byOwner.TryAppend(byOwner_.View()); !appended) {
        return appended;
    }

    // 가상 항목을 먼저 옮긴다(실패하면 out은 그대로다).
    if (auto copied = CopyDerivedTo(out); !copied) {
        return copied;
    }

    out.entries_ = Move(entries);
    out.byId_ = Move(byId);
    out.byOwner_ = Move(byOwner);
    out.diagnostics_ = Move(diagnostics);
    out.folders_ = Move(folders);
    out.revision_ = revision_;
    return Result<void>::Success();
}

void AssetIndex::AdoptContentHashes(const AssetIndex& from, Span<const AssetId> ids) noexcept {
    for (const AssetId id : ids) {
        const AssetIndexEntry* source = SoleSnapshotEntry(from, id);
        const AssetIndexEntry* found = SoleSnapshotEntry(*this, id);
        // 가상 항목은 entries_에 없고 해시도 이미 있다.
        if (source == nullptr || found == nullptr || found->derived || !source->hasContentHash ||
            source->mount != found->mount || source->fileName.View() != found->fileName.View() ||
            source->fileBytes != found->fileBytes ||
            source->modifiedTicks != found->modifiedTicks) {
            continue;
        }

        AssetIndexEntry& target = entries_[static_cast<usize>(found - entries_.Data())];
        target.contentHash = source->contentHash;
        target.contentHashBytes = source->contentHashBytes;
        target.contentHashTicks = source->contentHashTicks;
        target.hasContentHash = true;
    }
}

Result<void> AssetIndex::MarkCopy(AssetId copy, AssetId original,
                                  const AssetCopyUse& use) noexcept {
    if (original.IsNull() || original == copy) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindById(copy);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    AssetIndexEntry& entry = entries_[static_cast<usize>(found.Value() - entries_.Data())];
    entry.copyOf = original;
    entry.copyUse = use;
    return Result<void>::Success();
}

} // namespace rocks
