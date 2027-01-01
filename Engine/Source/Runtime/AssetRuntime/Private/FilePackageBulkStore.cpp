#include <AssetRuntime/FilePackageBulkStore.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageRangeReader.h>
#include <Core/Assert.h>
#include <Core/Hash/Crc32.h>
#include <Core/FileError.h>
#include <ContentHashing/ContentHasher.h>

// 패키지 bulk 저장소 구현이다(Docs/Design/AssetSystem 6.1절, 7.1절 15 — A2c1).
namespace rocks {

namespace {

Result<void> Fail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                  AssetId asset, uint32 section, uint64 detail) noexcept {
    if (failure != nullptr) {
        failure->code = code;
        failure->error = error;
        failure->asset = asset;
        failure->section = section;
        failure->detail = detail;
        failure->reported = false;
    }

    return Result<void>::Failure(error);
}

constexpr uint32 BulkSection = static_cast<uint32>(PackageSectionKind::Bulk);

} // namespace

// 열린 핸들 하나다.
struct PackageFileCache::Entry {
    explicit Entry(Allocator& allocator) noexcept : path(allocator) {
    }

    String path;
    FilePackageRangeReader reader;
    PackageFingerprint fingerprint{};
    uint64 lastUse = 0;
};

PackageFileCache::PackageFileCache(Allocator& allocator, platform::FileSystem& files,
                                   usize capacity) noexcept
    : allocator_(&allocator), files_(&files), capacity_(capacity), entries_(allocator) {
}

PackageFileCache::~PackageFileCache() = default;

Result<PackageRangeReader*> PackageFileCache::Acquire(StringView path,
                                                      const PackageFingerprint& expected,
                                                      AssetDiagnostic* failure) noexcept {
    using Out = PackageRangeReader*;
    if (capacity_ == 0) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    ++clock_;
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->path.View() == path) {
            if (!(entry->fingerprint == expected)) {
                (void)Fail(failure, AssetDiagnosticCode::ExternalModification,
                           ErrorCode::StaleHandle, AssetId{}, 0, 0);
                Close(path);
                return Result<Out>::Failure(ErrorCode::StaleHandle);
            }

            entry->lastUse = clock_;
            return Result<Out>::Success(&entry->reader);
        }
    }

    // 자리가 없으면 가장 오래 쓰지 않은 핸들을 닫는다.
    if (entries_.Size() == capacity_) {
        usize oldest = 0;
        for (usize index = 1; index < entries_.Size(); ++index) {
            oldest = entries_[index]->lastUse < entries_[oldest]->lastUse ? index : oldest;
        }

        (void)entries_.TryRemoveAt(oldest);
    }

    auto made = UniquePtr<Entry>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<Out>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    if (auto assigned = entry.path.TryAssign(path); !assigned) {
        return Result<Out>::Failure(assigned.Error());
    }

    if (auto opened = entry.reader.Open(*files_, path); !opened) {
        (void)Fail(failure, AssetDiagnosticCode::None, opened.Error(), AssetId{}, 0, 0);
        return Result<Out>::Failure(opened.Error());
    }

    auto fingerprint = ReadPackageFingerprint(*allocator_, entry.reader, failure);
    if (!fingerprint) {
        return Result<Out>::Failure(fingerprint.Error());
    }

    if (!(fingerprint.Value() == expected)) {
        (void)Fail(failure, AssetDiagnosticCode::ExternalModification, ErrorCode::StaleHandle,
                   AssetId{}, 0, 0);
        return Result<Out>::Failure(ErrorCode::StaleHandle);
    }

    entry.fingerprint = fingerprint.Value();
    entry.lastUse = clock_;
    if (auto pushed = entries_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<Out>::Failure(pushed.Error());
    }

    return Result<Out>::Success(&entries_[entries_.Size() - 1]->reader);
}

void PackageFileCache::CloseUnder(StringView directory) noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        const StringView path = entries_[index - 1]->path.View();
        if (path.ByteCount() > directory.ByteCount() &&
            path.StartsWith(directory, StringComparison::CaseSensitive) &&
            path.Data()[directory.ByteCount()] == '/') {
            (void)entries_.TryRemoveAt(index - 1);
        }
    }
}

void PackageFileCache::Close(StringView path) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index]->path.View() == path) {
            (void)entries_.TryRemoveAt(index);
            return;
        }
    }
}

// id 하나의 bulk다. 파일 entry(fileId != 0)이거나 메모리에만 있는 것이다. raw는 처음 읽을 때
// 채우고 저장소 수명까지 옮기지 않는다(span 유효).
struct FilePackageBulkStore::Slot {
    explicit Slot(Allocator& allocator) noexcept : raw(allocator), stored(allocator) {
    }

    PackageBulkEntry entry{};
    uint32 fileId = 0;
    uint64 fileOffset = 0;
    uint64 rawBytes = 0;
    ContentHash hash{};
    bool loaded = false;
    Array<uint8> raw;
    // 실행 취소용으로 남긴 것이면 그때의 꼬리표(0 = 아님)와, 파일에서 읽어 둔 저장 byte다(23.3절 —
    // entry의 codec·crc32로 푼다).
    uint64 retainTag = 0;
    bool hasStored = false;
    Array<uint8> stored;
    // raw가 있는 임시 파일의 번호(0 = 없음)와, UnsavedBulkSpill에 센 메모리 byte 수다(7.1절 28).
    uint64 spilled = 0;
    uint64 held = 0;
    // 임시 파일을 지워 읽을 수 없는지다(DropSpilled).
    bool dropped = false;
};

FilePackageBulkStore::FilePackageBulkStore(Allocator& allocator, PackageFileCache& cache,
                                           UnsavedBulkSpill* spill) noexcept
    : allocator_(&allocator), cache_(&cache), spill_(spill), path_(allocator), slots_(allocator),
      stored_(allocator), table_(allocator) {
}

FilePackageBulkStore::~FilePackageBulkStore() {
    for (UniquePtr<Slot>& slot : slots_) {
        ReleaseHeld(*slot);
        ReleaseSpilled(*slot);
    }

    // 닫은 패키지의 핸들이 캐시에 남아 디렉터리 이동·삭제를 막지 않게 닫는다.
    ReleaseFile();
}

void FilePackageBulkStore::ReleaseFile() noexcept {
    if (!path_.IsEmpty()) {
        cache_->Close(path_.View());
        path_.Clear();
    }
}

Result<void> FilePackageBulkStore::Attach(StringView path, const PackageFingerprint& fingerprint,
                                          AssetId asset, uint64 bulkSectionOffset,
                                          Span<const PackageBulkEntry> entries) noexcept {
    if (path.IsEmpty() || IsAttached() || table_.Count() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 실패하면 호출 전 slot까지만 남긴다(Detach 뒤의 slot은 이미 준 span의 raw를 갖는다 — 지우지
    // 않는다).
    const usize base = slots_.Size();
    if (auto reserved = slots_.TryReserve(base + entries.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = table_.Reserve(entries.Size()); !reserved) {
        return reserved;
    }

    if (auto assigned = path_.TryAssign(path); !assigned) {
        return assigned;
    }

    for (const PackageBulkEntry& entry : entries) {
        auto slot = UniquePtr<Slot>::TryMake(*allocator_, *allocator_);
        if (!slot) {
            (void)slots_.TryResize(base);
            table_.Clear();
            path_.Clear();
            return Result<void>::Failure(slot.Error());
        }

        slot.Value()->entry = entry;
        slot.Value()->fileId = entry.bulkId;
        slot.Value()->fileOffset = bulkSectionOffset + entry.offset;
        slot.Value()->rawBytes = entry.rawBytes;
        slot.Value()->hash = entry.hash;
        (void)table_.Insert(entry.bulkId, slots_.Size());
        (void)slots_.TryPushBack(Move(slot.Value()));
    }

    fingerprint_ = fingerprint;
    asset_ = asset;
    ++revision_;
    return Result<void>::Success();
}

Result<FilePackageBulkStore::Slot*>
FilePackageBulkStore::FindSlot(const BulkDataRef& ref) const noexcept {
    if (ref.IsEmpty()) {
        return Result<Slot*>::Failure(ErrorCode::InvalidArgument);
    }

    const usize* index = table_.Find(ref.bulkId);
    if (index == nullptr) {
        return Result<Slot*>::Failure(ErrorCode::NotFound);
    }

    Slot& slot = *slots_[*index];
    if (slot.rawBytes != ref.rawBytes || !(slot.hash == ref.hash)) {
        return Result<Slot*>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<Slot*>::Success(&slot);
}

Result<void> FilePackageBulkStore::ReadStored(const Slot& slot, Array<uint8>& out,
                                              AssetDiagnostic* failure) const noexcept {
    auto reader = cache_->Acquire(path_.View(), fingerprint_, failure);
    if (!reader) {
        if (failure != nullptr) {
            failure->asset = asset_;
            failure->section = BulkSection;
            failure->detail = slot.fileId;
        }

        return Result<void>::Failure(reader.Error());
    }

    if (auto sized = out.TryResize(static_cast<usize>(slot.entry.storedBytes)); !sized) {
        return Fail(failure, AssetDiagnosticCode::None, sized.Error(), asset_, BulkSection,
                    slot.fileId);
    }

    if (auto read = reader.Value()->ReadAt(slot.fileOffset, out.View()); !read) {
        return Fail(failure, AssetDiagnosticCode::None, read.Error(), asset_, BulkSection,
                    slot.fileId);
    }

    return Result<void>::Success();
}

Result<void> FilePackageBulkStore::Decode(const Slot& slot, Array<uint8>& out,
                                          AssetDiagnostic* failure) const noexcept {
    if (slot.dropped) {
        return Fail(failure, AssetDiagnosticCode::None, ErrorCode::NotFound, asset_, BulkSection,
                    slot.fileId);
    }

    if (slot.spilled != 0) {
        auto read = spill_->Read(slot.spilled, slot.rawBytes, out);
        if (read && !(ContentHasher::Hash(out.View()) == slot.hash)) {
            read = Result<void>::Failure(ErrorCode::CorruptData);
        }

        return read ? Result<void>::Success()
                    : Fail(failure, AssetDiagnosticCode::None, read.Error(), asset_, BulkSection,
                           slot.fileId);
    }

    Array<uint8> read(*allocator_);
    if (!slot.hasStored) {
        if (auto done = ReadStored(slot, read, failure); !done) {
            return done;
        }
    }

    const Array<uint8>& stored = slot.hasStored ? slot.stored : read;
    if (Crc32(stored.View()) != slot.entry.crc32) {
        return Fail(failure, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData, asset_,
                    BulkSection, slot.fileId);
    }

    // raw를 잡기 전에 Zstd 컨테이너 헤더의 rawSize를 대조한다(손상된 표로 큰 할당을 하지 않게).
    if (auto decoded = DecodePackageBulkEntry(slot.entry, stored.View(), out, *allocator_);
        !decoded) {
        return decoded.Error() == ErrorCode::OutOfMemory
                   ? Fail(failure, AssetDiagnosticCode::None, decoded.Error(), asset_, BulkSection,
                          slot.fileId)
                   : Fail(failure, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData,
                          asset_, BulkSection, slot.fileId);
    }

    return Result<void>::Success();
}

Result<void> FilePackageBulkStore::Load(Slot& slot, AssetDiagnostic* failure) noexcept {
    Array<uint8> raw(*allocator_);
    if (auto decoded = Decode(slot, raw, failure); !decoded) {
        return decoded;
    }

    // 임시 파일에 있던 것을 메모리로 옮긴다: 이제 메모리에 센다(상한을 넘어도 — 부르는 쪽이 저장소
    // 수명까지 남는 읽기를 골랐다).
    if (slot.spilled != 0) {
        spill_->Hold(raw.Size());
        slot.held = raw.Size();
        ReleaseSpilled(slot);
    }

    slot.raw = Move(raw);
    slot.loaded = true;
    return Result<void>::Success();
}

Result<void> FilePackageBulkStore::Keep(Slot& slot, Array<uint8>&& raw) noexcept {
    const uint64 bytes = raw.Size();
    if (spill_ != nullptr && !spill_->Fits(bytes)) {
        auto written = spill_->Write(raw.View());
        if (!written) {
            return Result<void>::Failure(written.Error());
        }

        slot.spilled = written.Value();
        raw = Array<uint8>(*allocator_);
        return Result<void>::Success();
    }

    if (spill_ != nullptr) {
        spill_->Hold(bytes);
        slot.held = bytes;
    }

    slot.raw = Move(raw);
    slot.loaded = true;
    return Result<void>::Success();
}

void FilePackageBulkStore::ReleaseHeld(Slot& slot) noexcept {
    if (slot.held != 0) {
        spill_->Unhold(slot.held);
        slot.held = 0;
    }
}

void FilePackageBulkStore::ReleaseSpilled(Slot& slot) noexcept {
    if (slot.spilled != 0) {
        spill_->Remove(slot.spilled);
        slot.spilled = 0;
    }
}

void FilePackageBulkStore::DropSpilled() noexcept {
    for (UniquePtr<Slot>& slot : slots_) {
        slot->dropped = slot->dropped || (slot->spilled != 0 && !slot->loaded);
        ReleaseSpilled(*slot);
    }
}

Result<Span<const uint8>> FilePackageBulkStore::Read(const BulkDataRef& ref,
                                                     AssetDiagnostic* failure) noexcept {
    using Out = Span<const uint8>;
    auto slot = FindSlot(ref);
    if (!slot) {
        return Result<Out>::Failure(slot.Error());
    }

    if (!slot.Value()->loaded) {
        if (auto loaded = Load(*slot.Value(), failure); !loaded) {
            return Result<Out>::Failure(loaded.Error());
        }
    }

    return Result<Out>::Success(slot.Value()->raw.View());
}

Result<Span<const uint8>> FilePackageBulkStore::ReadBulk(const BulkDataRef& ref) noexcept {
    return Read(ref, nullptr);
}

Result<Span<const uint8>> FilePackageBulkStore::ReadTransientBulk(const BulkDataRef& ref,
                                                                  Array<uint8>& scratch) noexcept {
    using Out = Span<const uint8>;
    auto slot = FindSlot(ref);
    if (!slot) {
        return Result<Out>::Failure(slot.Error());
    }

    if (slot.Value()->loaded) {
        return Result<Out>::Success(slot.Value()->raw.View());
    }

    if (auto decoded = Decode(*slot.Value(), scratch, nullptr); !decoded) {
        return Result<Out>::Failure(decoded.Error());
    }

    return Result<Out>::Success(scratch.View());
}

Result<PackageStoredBulk> FilePackageBulkStore::ReadStoredBulk(const BulkDataRef& ref) noexcept {
    using Out = PackageStoredBulk;
    auto slot = FindSlot(ref);
    if (!slot) {
        return Result<Out>::Failure(slot.Error());
    }

    const Slot& found = *slot.Value();
    if (!found.hasStored) {
        if (found.fileId == 0 || !IsAttached()) {
            return Result<Out>::Failure(ErrorCode::NotFound);
        }

        if (auto read = ReadStored(found, stored_, nullptr); !read) {
            return Result<Out>::Failure(read.Error());
        }
    }

    PackageStoredBulk out;
    out.codec = found.entry.codec;
    out.crc32 = found.entry.crc32;
    out.rawBytes = found.rawBytes;
    out.hash = found.hash;
    out.stored = found.hasStored ? found.stored.View() : stored_.View();
    return Result<Out>::Success(out);
}

Result<BulkDataRef> FilePackageBulkStore::AddUnsaved(Array<uint8>&& raw) noexcept {
    Array<uint8> bytes = Move(raw);
    if (nextUnsaved_ >= UnsavedBulkIdBit) {
        return Result<BulkDataRef>::Failure(ErrorCode::CapacityExceeded);
    }

    auto slot = UniquePtr<Slot>::TryMake(*allocator_, *allocator_);
    if (!slot) {
        return Result<BulkDataRef>::Failure(slot.Error());
    }

    if (auto reserved = slots_.TryReserve(slots_.Size() + 1); !reserved) {
        return Result<BulkDataRef>::Failure(reserved.Error());
    }

    BulkDataRef ref;
    ref.bulkId = UnsavedBulkIdBit | nextUnsaved_;
    ref.rawBytes = bytes.Size();
    ref.hash = ContentHasher::Hash(bytes.View());
    if (auto inserted = table_.Insert(ref.bulkId, slots_.Size()); !inserted) {
        return Result<BulkDataRef>::Failure(inserted.Error());
    }

    slot.Value()->rawBytes = ref.rawBytes;
    slot.Value()->hash = ref.hash;
    if (auto kept = Keep(*slot.Value(), Move(bytes)); !kept) {
        (void)table_.Erase(ref.bulkId);
        return Result<BulkDataRef>::Failure(kept.Error());
    }

    (void)slots_.TryPushBack(Move(slot.Value()));
    ++nextUnsaved_;
    ++revision_;
    return Result<BulkDataRef>::Success(ref);
}

Result<BulkDataRef> FilePackageBulkStore::CopyFrom(PackageBulkStore& source, const BulkDataRef& ref,
                                                   AssetDiagnostic* failure) noexcept {
    auto bytes = source.Read(ref, failure);
    if (!bytes) {
        return Result<BulkDataRef>::Failure(bytes.Error());
    }

    Array<uint8> copy(*allocator_);
    if (auto appended = copy.TryAppend(bytes.Value()); !appended) {
        return Result<BulkDataRef>::Failure(appended.Error());
    }

    return AddUnsaved(Move(copy));
}

Result<void> FilePackageBulkStore::Rebind(StringView path, const PackageFingerprint& fingerprint,
                                          uint64 bulkSectionOffset,
                                          Span<const PackageBulkEntry> entries,
                                          Span<const BulkRemapEntry> remap,
                                          const BulkRetention* retention) noexcept {
    BulkRebindPlan plan(*allocator_);
    if (auto prepared =
            PrepareRebind(plan, path, fingerprint, bulkSectionOffset, entries, remap, retention);
        !prepared) {
        return prepared;
    }

    CommitRebind(plan);
    return Result<void>::Success();
}

Result<void> FilePackageBulkStore::PrepareRebind(BulkRebindPlan& plan, StringView path,
                                                 const PackageFingerprint& fingerprint,
                                                 uint64 bulkSectionOffset,
                                                 Span<const PackageBulkEntry> entries,
                                                 Span<const BulkRemapEntry> remap,
                                                 const BulkRetention* retention) const noexcept {
    plan.ready_ = false;
    plan.table_.Clear();
    plan.updates_.Clear();
    plan.kept_.Clear();
    plan.retained_.Clear();
    plan.lost_ = 0;
    plan.lostError_ = ErrorCode::None;
    plan.applied_ = retention != nullptr ? retention->applied : retentionApplied_;
    if (path.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 먼저 모두 검사하고 새 표·갱신 목록을 만든다(저장소는 바꾸지 않는다).
    if (auto reserved = plan.table_.Reserve(remap.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = plan.updates_.TryReserve(remap.Size()); !reserved) {
        return reserved;
    }

    for (const BulkRemapEntry& row : remap) {
        const usize* index = table_.Find(row.oldId);
        if (index == nullptr || row.newId == 0 || row.newId > entries.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const PackageBulkEntry& entry = entries[row.newId - 1];
        const Slot& slot = *slots_[*index];
        if (entry.bulkId != row.newId || entry.rawBytes != slot.rawBytes ||
            !(entry.hash == slot.hash)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 자리를 미리 잡았다(Reserve) — 같은 옛 id 두 번은 앞 항목이 남는다(writer는 유일하게
        // 준다).
        (void)plan.table_.Insert(row.oldId, *index);
        (void)plan.updates_.TryPushBack(
            BulkRebindPlan::Update{*index, entry, row.newId, bulkSectionOffset + entry.offset});
    }

    if (auto assigned = plan.path_.TryAssign(path); !assigned) {
        return assigned;
    }

    if (retention != nullptr && retention->newest != 0) {
        table_.ForEach([&](const uint32& id, const usize& index) noexcept {
            if (plan.table_.Find(id) == nullptr) {
                Retain(plan, id, index, *retention);
            }
        });
    }

    if (auto sized = plan.kept_.TryResize(slots_.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < plan.kept_.Size(); ++index) {
        plan.kept_[index] = false;
    }

    plan.table_.ForEach(
        [&](const uint32&, const usize& index) noexcept { plan.kept_[index] = true; });
    plan.fingerprint_ = fingerprint;
    plan.revision_ = revision_;
    plan.ready_ = true;
    return Result<void>::Success();
}

void FilePackageBulkStore::ReleaseStored(Slot& slot) noexcept {
    slot.stored = Array<uint8>(*allocator_);
    slot.hasStored = false;
    slot.retainTag = 0;
}

void FilePackageBulkStore::Retain(BulkRebindPlan& plan, uint32 id, usize index,
                                  const BulkRetention& retention) const noexcept {
    const Slot& slot = *slots_[index];
    BulkRebindPlan::Retained kept(*allocator_);
    kept.slot = index;
    kept.tag = retention.newest;
    // 앞 저장이 남겼고 그 뒤 실행 취소를 적용한 적이 없으면 계속 끊겨 있었다. 그러면 되살릴 수 있는
    // 기록은 여전히 그때의 꼬리표 이하뿐이다.
    if (slot.retainTag != 0 && retention.applied == retentionApplied_) {
        if (slot.retainTag < retention.oldest) {
            return;
        }

        kept.tag = slot.retainTag;
    }

    Result<void> ready = Result<void>::Success();
    // 이미 푼 raw와 앞 저장이 읽어 둔 저장 byte, 임시 파일은 저장소가 쥐고 있다.
    if (!slot.loaded && !slot.hasStored && slot.spilled == 0) {
        ready = ReadStored(slot, kept.stored, nullptr);
        if (ready && Crc32(kept.stored.View()) != slot.entry.crc32) {
            ready = Result<void>::Failure(ErrorCode::CorruptData);
        }

        kept.hasStored = true;
    }

    // 표에 넣는 것이 마지막이다(남긴 기록 없이 표에만 있는 id를 만들지 않는다).
    if (ready) {
        ready = plan.retained_.TryPushBack(Move(kept));
    }

    if (ready) {
        if (auto inserted = plan.table_.Insert(id, index); !inserted) {
            (void)plan.retained_.TryRemoveAt(plan.retained_.Size() - 1);
            ready = Result<void>::Failure(inserted.Error());
        }
    }

    if (!ready) {
        plan.lostError_ = plan.lost_ == 0 ? ready.Error() : plan.lostError_;
        ++plan.lost_;
    }
}

void FilePackageBulkStore::CommitRebind(BulkRebindPlan& plan) noexcept {
    ROCKS_ASSERT(plan.ready_ && plan.revision_ == revision_);
    for (const BulkRebindPlan::Update& update : plan.updates_) {
        Slot& slot = *slots_[update.slot];
        slot.entry = update.entry;
        slot.fileId = update.fileId;
        slot.fileOffset = update.fileOffset;
        // 되살아난 bulk와 임시 파일에 있던 bulk는 새 파일에서 읽는다(23.2절 5, 7.1절 28).
        ReleaseStored(slot);
        ReleaseSpilled(slot);
    }

    // 표에서 빠진 id의 slot은 파일 연결과 쥔 저장 byte·임시 파일만 놓는다(이미 푼 raw는 남는다).
    for (usize index = 0; index < plan.kept_.Size(); ++index) {
        if (!plan.kept_[index]) {
            slots_[index]->fileId = 0;
            ReleaseStored(*slots_[index]);
            ReleaseSpilled(*slots_[index]);
        }
    }

    for (BulkRebindPlan::Retained& kept : plan.retained_) {
        Slot& slot = *slots_[kept.slot];
        slot.fileId = 0;
        slot.retainTag = kept.tag;
        if (kept.hasStored) {
            slot.stored = Move(kept.stored);
            slot.hasStored = true;
        }
    }

    plan.retained_.Clear();
    retentionApplied_ = plan.applied_;

    if (!path_.IsEmpty()) {
        cache_->Close(path_.View());
    }

    table_ = Move(plan.table_);
    path_ = Move(plan.path_);
    fingerprint_ = plan.fingerprint_;
    ++revision_;
    plan.ready_ = false;
}

Result<void> FilePackageBulkStore::Detach(AssetDiagnostic* failure) noexcept {
    for (UniquePtr<Slot>& slot : slots_) {
        if (slot->loaded || slot->fileId == 0 || slot->spilled != 0) {
            continue;
        }

        Array<uint8> raw(*allocator_);
        if (auto decoded = Decode(*slot, raw, failure); !decoded) {
            return decoded;
        }

        if (auto kept = Keep(*slot, Move(raw)); !kept) {
            return Fail(failure, AssetDiagnosticCode::None, kept.Error(), asset_, BulkSection,
                        slot->fileId);
        }
    }

    if (!path_.IsEmpty()) {
        cache_->Close(path_.View());
    }

    path_.Clear();
    ++revision_;
    return Result<void>::Success();
}

uint64 FilePackageBulkStore::RetainedBytes(uint64 oldest) const noexcept {
    uint64 bytes = 0;
    for (const UniquePtr<Slot>& slot : slots_) {
        bytes += slot->hasStored && slot->retainTag >= oldest ? slot->stored.Size() : 0;
    }

    return bytes;
}

usize FilePackageBulkStore::UnloadedCount() const noexcept {
    if (!IsAttached()) {
        return 0;
    }

    usize count = 0;
    for (const UniquePtr<Slot>& slot : slots_) {
        // 임시 파일로 옮긴 것(도중에 실패한 Detach)은 패키지 파일 없이 읽을 수 있다.
        count += !slot->loaded && slot->spilled == 0 && slot->fileId != 0 ? 1 : 0;
    }

    return count;
}

Result<void> FilePackageBulkStore::RemoveUnsaved(const BulkDataRef& ref) noexcept {
    auto found = FindSlot(ref);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 파일에서 온 id는 실행 취소용으로 남아 파일 연결이 없어도 저장하지 않은 bulk가 아니다.
    Slot& slot = *found.Value();
    if (slot.fileId != 0 || (ref.bulkId & UnsavedBulkIdBit) == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // slot은 자리만 남긴다(표의 index가 slots_ 자리를 가리킨다) — raw는 놓는다.
    (void)table_.Erase(ref.bulkId);
    slot.raw = Array<uint8>(*allocator_);
    slot.loaded = false;
    ReleaseHeld(slot);
    ReleaseSpilled(slot);
    slot.rawBytes = 0;
    slot.hash = ContentHash{};
    ReleaseStored(slot);
    ++revision_;
    return Result<void>::Success();
}

Result<uint32> FilePackageBulkStore::FileBulkId(const BulkDataRef& ref) const noexcept {
    const usize* index = table_.Find(ref.bulkId);
    if (index == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    return Result<uint32>::Success(slots_[*index]->fileId);
}

Result<bool> FilePackageBulkStore::LocateFile(const BulkDataRef& ref,
                                              PackageBulkFile& out) const noexcept {
    auto slot = FindSlot(ref);
    if (!slot) {
        return Result<bool>::Failure(slot.Error());
    }

    // 실행 취소용으로 남긴 것(hasStored)의 자리는 옛 파일의 것이다.
    const Slot& found = *slot.Value();
    if (found.fileId == 0 || found.hasStored || !IsAttached()) {
        return Result<bool>::Success(false);
    }

    if (auto copied = out.path.TryAssign(path_.View()); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    out.fingerprint = fingerprint_;
    out.offset = found.fileOffset;
    out.entry = found.entry;
    return Result<bool>::Success(true);
}

} // namespace rocks
