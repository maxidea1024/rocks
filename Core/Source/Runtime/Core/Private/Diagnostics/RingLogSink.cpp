#include <Core/Diagnostics/LogEvent.h>
#include <Core/Diagnostics/RingLogSink.h>

namespace rocks {

namespace {

// 덮어쓸 자리의 버퍼가 너무 크면 새로 만든다(큰 메시지 한 번이 버퍼를 계속 키운 채 남지 않게).
void ReleaseOversized(String& text, Allocator& allocator) noexcept {
    if (text.ByteCapacity() > RingLogRetainedMessageBytes) {
        text = String(allocator);
    }
}

} // namespace

Result<SharedPtr<RingLogSink>> RingLogSink::Create(Allocator& allocator, usize capacity) noexcept {
    if (capacity == 0) {
        return Result<SharedPtr<RingLogSink>>::Failure(ErrorCode::InvalidArgument);
    }

    auto sink = SharedPtr<RingLogSink>::TryMake(allocator, allocator, capacity);
    if (!sink) {
        return sink;
    }

    // Write 중 배열이 다시 자라지 않게 자리를 미리 잡는다.
    if (auto reserved = sink.Value()->entries_.TryReserve(capacity); !reserved) {
        return Result<SharedPtr<RingLogSink>>::Failure(reserved.Error());
    }

    return sink;
}

RingLogSink::RingLogSink(Allocator& allocator, usize capacity) noexcept
    : allocator_(allocator), capacity_(capacity), entries_(allocator) {
}

Result<void> RingLogSink::Write(const LogEvent& event) noexcept {
    if (capacity_ == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard lock(mutex_);
    const bool appended = entries_.Size() < capacity_;
    RingLogEntry* slot = nullptr;
    if (appended) {
        if (auto added = entries_.TryPushBack(RingLogEntry(allocator_)); !added) {
            return added;
        }

        slot = &entries_[entries_.Size() - 1];
    } else {
        // 가득 찼으면 가장 오래된 자리를 덮는다(문자열 버퍼를 다시 쓴다).
        slot = &entries_[first_];
        first_ = (first_ + 1) % capacity_;
        ReleaseOversized(slot->message, allocator_);
    }

    auto copied = slot->category.TryAssign(event.category);
    if (copied) {
        copied = slot->message.TryAssign(event.message);
    }

    if (!copied && appended) {
        // 새 자리는 넣지 않은 것으로 되돌린다(판·순서 번호 그대로). 자리가 있으니 실패하지 않는다.
        (void)entries_.TryPopBack();
        return copied;
    }

    slot->lost = !copied;
    if (!copied) {
        // 덮어쓴 자리는 잃은 항목으로 남긴다(앞 기록의 글자와 섞이지 않게 비운다).
        slot->category.Clear();
        slot->message.Clear();
    }

    slot->level = event.level;
    slot->sequence = nextSequence_++;
    ++revision_;
    return copied;
}

Result<bool> RingLogSink::Read(uint64& revision, Array<RingLogEntry>& out) noexcept {
    platform::LockGuard lock(mutex_);
    if (revision == revision_) {
        return Result<bool>::Success(false);
    }

    // 다 만든 뒤에만 바꾼다(실패하면 out·revision 그대로).
    Array<RingLogEntry> copy(out.GetAllocator());
    if (auto reserved = copy.TryReserve(entries_.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (usize i = 0; i < entries_.Size(); ++i) {
        const RingLogEntry& entry = entries_[(first_ + i) % entries_.Size()];
        RingLogEntry item(out.GetAllocator());
        auto copied = item.category.TryAssign(entry.category.View());
        if (copied) {
            copied = item.message.TryAssign(entry.message.View());
        }

        if (!copied) {
            return Result<bool>::Failure(copied.Error());
        }

        item.level = entry.level;
        item.sequence = entry.sequence;
        item.lost = entry.lost;
        // 위에서 자리를 잡아 두어 실패하지 않는다.
        (void)copy.TryPushBack(Move(item));
    }

    out = Move(copy);
    revision = revision_;
    return Result<bool>::Success(true);
}

void RingLogSink::Clear() noexcept {
    platform::LockGuard lock(mutex_);
    entries_.Clear();
    first_ = 0;
    ++revision_;
}

usize RingLogSink::Capacity() const noexcept {
    return capacity_;
}

} // namespace rocks
