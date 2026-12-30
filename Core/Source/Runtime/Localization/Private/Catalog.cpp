#include "LocalizationInternal.h"
#include <Base/Checked.h>
#include <Core/Algorithms.h>

namespace rocks::detail {

Result<void> RetainCatalog(CatalogData* data) noexcept {
    platform::LockGuard lock(data->gate);
    if (data->references == NumericLimits<uint64>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }
    ++data->references;
    return Result<void>::Success();
}

void ReleaseCatalog(CatalogData* data) noexcept {
    if (!data) {
        return;
    }
    bool last = false;
    {
        platform::LockGuard lock(data->gate);
        if (data->references == 0) {
            platform::Fatal("Catalog reference underflow");
        }
        last = --data->references == 0;
    }
    if (last) {
        Allocator* allocator = data->allocator;
        NoteTextObjectDestroyed(*allocator);
        DestroyAt(data);
        if (!allocator->Deallocate(data)) {
            platform::Fatal("Catalog allocation ownership mismatch");
        }
    }
}

} // namespace rocks::detail

namespace rocks {

CatalogSnapshot::CatalogSnapshot(CatalogSnapshot&& other) noexcept : data_(other.data_) {
    other.data_ = nullptr;
}

CatalogSnapshot& CatalogSnapshot::operator=(CatalogSnapshot&& other) noexcept {
    if (this != &other) {
        detail::CatalogData* previous = data_;
        data_ = other.data_;
        other.data_ = nullptr;
        detail::ReleaseCatalog(previous);
    }
    return *this;
}

CatalogSnapshot::~CatalogSnapshot() noexcept {
    Reset();
}

void CatalogSnapshot::Reset() noexcept {
    detail::CatalogData* previous = data_;
    data_ = nullptr;
    detail::ReleaseCatalog(previous);
}

bool CatalogSnapshot::IsValid() const noexcept {
    return data_ != nullptr;
}

StringView CatalogSnapshot::Culture() const noexcept {
    return data_ ? data_->culture.View() : StringView{};
}

uint64 CatalogSnapshot::Revision() const noexcept {
    return data_ ? data_->revision : 0;
}

usize CatalogSnapshot::EntryCount() const noexcept {
    return data_ ? data_->ids.Size() : 0;
}

Result<CatalogSnapshot> CatalogSnapshot::Clone() const noexcept {
    if (!data_) {
        return Result<CatalogSnapshot>::Failure(ErrorCode::InvalidArgument);
    }
    auto retained = detail::RetainCatalog(data_);
    if (!retained) {
        return Result<CatalogSnapshot>::Failure(retained.Error());
    }
    return Result<CatalogSnapshot>::Success(CatalogSnapshot(data_));
}

Result<CatalogSnapshot> CatalogSnapshot::Allocate(StringView culture, uint64 revision) noexcept {
    Allocator& allocator = detail::CurrentTextAllocator();
    auto memory = allocator.Allocate(sizeof(detail::CatalogData), alignof(detail::CatalogData));
    if (!memory) {
        return Result<CatalogSnapshot>::Failure(memory.Error());
    }

    if (!memory.Value()) {
        platform::Fatal("Allocator returned null Catalog data");
    }

    detail::NoteTextObjectCreated(allocator);
    CatalogSnapshot owned(InitializeAt<detail::CatalogData>(memory.Value(), allocator));
    owned.data_->revision = revision;
    auto copied = owned.data_->culture.TryAssign(culture);
    if (!copied) {
        return Result<CatalogSnapshot>::Failure(copied.Error());
    }

    return Result<CatalogSnapshot>::Success(Move(owned));
}

Result<CatalogSnapshot> CatalogSnapshot::Create(StringView culture, uint64 revision,
                                                Span<const CatalogEntry> entries,
                                                CatalogLimits limits) noexcept {
    Allocator& allocator = detail::CurrentTextAllocator();
    if (culture.IsEmpty() || revision == 0 || limits.maxEntries > MaxCatalogEntries ||
        limits.maxTotalBytes > MaxCatalogBytes) {
        return Result<CatalogSnapshot>::Failure(ErrorCode::InvalidArgument);
    }
    if (entries.Size() > limits.maxEntries || culture.ByteCount() > limits.maxTotalBytes) {
        return Result<CatalogSnapshot>::Failure(ErrorCode::CapacityExceeded);
    }
    auto validCulture = culture.ValidateUtf8();
    if (!validCulture) {
        return Result<CatalogSnapshot>::Failure(validCulture.Error());
    }
    usize bytes = culture.ByteCount();
    for (usize index = 0; index < entries.Size(); ++index) {
        if (entries[index].id == TextId{} || entries[index].sourceRevision == 0) {
            return Result<CatalogSnapshot>::Failure(ErrorCode::InvalidArgument);
        }

        if (!TryAdd(bytes, entries[index].translation.ByteCount(), bytes)) {
            return Result<CatalogSnapshot>::Failure(ErrorCode::Overflow);
        }

        if (bytes > limits.maxTotalBytes) {
            return Result<CatalogSnapshot>::Failure(ErrorCode::CapacityExceeded);
        }

        auto valid = entries[index].translation.ValidateUtf8();
        if (!valid) {
            return Result<CatalogSnapshot>::Failure(valid.Error());
        }
    }

    // 입력 색인을 TextId 순으로 정렬하고 이웃끼리 비교해 중복을 찾는다(O(n log n), 7.6절).
    // 항목 수는 MaxCatalogEntries 이하라 uint32 색인이면 된다.
    static_assert(MaxCatalogEntries <= NumericLimits<uint32>::Max());
    Array<uint32> order(allocator);
    auto orderReserved = order.TryReserve(entries.Size());
    if (!orderReserved) {
        return Result<CatalogSnapshot>::Failure(orderReserved.Error());
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        auto pushed = order.TryPushBack(static_cast<uint32>(index));
        if (!pushed) {
            return Result<CatalogSnapshot>::Failure(pushed.Error());
        }
    }

    algo::Sort(order.View(), [entries](uint32 left, uint32 right) noexcept {
        return GuidLess(entries[left].id, entries[right].id);
    });

    for (usize index = 1; index < order.Size(); ++index) {
        if (entries[order[index - 1]].id == entries[order[index]].id) {
            return Result<CatalogSnapshot>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto allocated = Allocate(culture, revision);
    if (!allocated) {
        return allocated;
    }

    CatalogSnapshot owned = Move(allocated.Value());
    detail::CatalogData& data = *owned.data_;
    const usize translationBytes = bytes - culture.ByteCount();
    auto idsReserved = data.ids.TryReserve(entries.Size());
    if (!idsReserved) {
        return Result<CatalogSnapshot>::Failure(idsReserved.Error());
    }

    auto slotsReserved = data.slots.TryReserve(entries.Size());
    if (!slotsReserved) {
        return Result<CatalogSnapshot>::Failure(slotsReserved.Error());
    }

    auto bytesReserved = data.translations.TryReserve(translationBytes);
    if (!bytesReserved) {
        return Result<CatalogSnapshot>::Failure(bytesReserved.Error());
    }

    for (usize index = 0; index < order.Size(); ++index) {
        const CatalogEntry& entry = entries[order[index]];
        detail::CatalogSlot slot;
        slot.sourceRevision = entry.sourceRevision;
        slot.offset = static_cast<uint32>(data.translations.ByteCount());
        slot.length = static_cast<uint32>(entry.translation.ByteCount());
        slot.unaccepted = entry.unaccepted ? 1u : 0u;
        auto idAdded = data.ids.TryPushBack(entry.id);
        if (!idAdded) {
            return Result<CatalogSnapshot>::Failure(idAdded.Error());
        }

        auto slotAdded = data.slots.TryPushBack(slot);
        if (!slotAdded) {
            return Result<CatalogSnapshot>::Failure(slotAdded.Error());
        }

        auto appended = data.translations.TryAppend(entry.translation);
        if (!appended) {
            return Result<CatalogSnapshot>::Failure(appended.Error());
        }
    }

    return Result<CatalogSnapshot>::Success(Move(owned));
}

CatalogStore::~CatalogStore() noexcept {
    Close();
}

Result<void> CatalogStore::Publish(const CatalogSnapshot& snapshot) noexcept {
    {
        platform::LockGuard lock(gate_);
        if (closed_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }
    }
    auto clone = snapshot.Clone();
    if (!clone) {
        return Result<void>::Failure(clone.Error());
    }
    CatalogSnapshot previous;
    {
        platform::LockGuard lock(gate_);
        if (closed_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }
        previous = Move(current_);
        current_ = Move(clone.Value());
    }
    // 이전 snapshot의 마지막 해제에서 allocator가 재진입해도 게시된 새 상태는 덮어쓰지 않는다.
    return Result<void>::Success();
}

Result<CatalogSnapshot> CatalogStore::Acquire() const noexcept {
    platform::LockGuard lock(gate_);
    if (closed_) {
        return Result<CatalogSnapshot>::Failure(ErrorCode::ShuttingDown);
    }
    if (!current_.IsValid()) {
        return Result<CatalogSnapshot>::Failure(ErrorCode::NotFound);
    }
    // Clone은 계수 gate만 사용하고 할당/해제 콜백을 실행하지 않는다.
    return current_.Clone();
}

void CatalogStore::Close() noexcept {
    CatalogSnapshot previous;
    {
        platform::LockGuard lock(gate_);
        closed_ = true;
        previous = Move(current_);
    }
}

} // namespace rocks
