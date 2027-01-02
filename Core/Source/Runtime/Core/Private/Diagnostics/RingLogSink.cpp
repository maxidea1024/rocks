#include <Core/Diagnostics/LogEvent.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Platform/Clock.h>

namespace rocks {

namespace {

// 덮어쓸 자리의 버퍼가 너무 크면 새로 만든다(큰 메시지 한 번이 버퍼를 계속 키운 채 남지 않게).
void ReleaseOversized(String& text, Allocator& allocator) noexcept {
    if (text.ByteCapacity() > RingLogRetainedMessageBytes) {
        text = String(allocator);
    }
}

// entry를 out의 allocator로 복사해 out 끝에 넣는다(실패하면 out 그대로).
Result<void> AppendRingLogEntryCopy(const RingLogEntry& entry, Array<RingLogEntry>& out) noexcept {
    RingLogEntry item(out.GetAllocator());
    auto copied = item.category.TryAssign(entry.category.View());
    if (copied) {
        copied = item.message.TryAssign(entry.message.View());
    }

    if (!copied) {
        return copied;
    }

    item.level = entry.level;
    item.sequence = entry.sequence;
    item.utcTicks = entry.utcTicks;
    item.frame = entry.frame;
    item.monotonicNanoseconds = entry.monotonicNanoseconds;
    item.lost = entry.lost;
    return out.TryPushBack(Move(item));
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
    : allocator_(allocator), capacity_(capacity),
      createdNanoseconds_(platform::MonotonicNanoseconds()), entries_(allocator) {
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
    slot->utcTicks = event.utcTicks;
    slot->frame = event.frame;
    slot->monotonicNanoseconds = event.monotonicNanoseconds;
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
        if (auto copied = AppendRingLogEntryCopy(entries_[(first_ + i) % entries_.Size()], copy);
            !copied) {
            return Result<bool>::Failure(copied.Error());
        }
    }

    out = Move(copy);
    revision = revision_;
    return Result<bool>::Success(true);
}

Result<RingLogReadSince> RingLogSink::ReadSince(uint64 afterSequence, uint64& clearEpoch,
                                                Array<RingLogEntry>& out) noexcept {
    platform::LockGuard lock(mutex_);
    const usize count = entries_.Size();
    const auto at = [&](usize i) noexcept -> const RingLogEntry& {
        return entries_[(first_ + i) % count];
    };

    RingLogReadSince result;
    result.reset = clearEpoch != clearEpoch_;
    result.oldestSequence = count > 0 ? at(0).sequence : nextSequence_;
    // 고리 순서로 순서 번호가 커지므로 afterSequence보다 큰 첫 자리를 이분 탐색한다.
    usize begin = 0;
    if (!result.reset) {
        usize high = count;
        while (begin < high) {
            const usize middle = begin + (high - begin) / 2;
            if (at(middle).sequence <= afterSequence) {
                begin = middle + 1;
            } else {
                high = middle;
            }
        }
    }

    result.added = count - begin;
    if (result.reset) {
        // 다 만든 뒤에만 바꾼다(실패하면 out·clearEpoch 그대로).
        Array<RingLogEntry> copy(out.GetAllocator());
        if (auto reserved = copy.TryReserve(count); !reserved) {
            return Result<RingLogReadSince>::Failure(reserved.Error());
        }

        for (usize i = 0; i < count; ++i) {
            if (auto copied = AppendRingLogEntryCopy(at(i), copy); !copied) {
                return Result<RingLogReadSince>::Failure(copied.Error());
            }
        }

        out = Move(copy);
        clearEpoch = clearEpoch_;
        return Result<RingLogReadSince>::Success(result);
    }

    // 덧붙이다 실패하면 덧붙인 것을 되돌린다(out 그대로).
    const usize before = out.Size();
    if (auto reserved = out.TryEnsureCapacity(before + result.added); !reserved) {
        return Result<RingLogReadSince>::Failure(reserved.Error());
    }

    for (usize i = begin; i < count; ++i) {
        if (auto copied = AppendRingLogEntryCopy(at(i), out); !copied) {
            (void)out.TryRemoveAt(before, out.Size() - before);
            return Result<RingLogReadSince>::Failure(copied.Error());
        }
    }

    return Result<RingLogReadSince>::Success(result);
}

void RingLogSink::Clear() noexcept {
    platform::LockGuard lock(mutex_);
    entries_.Clear();
    first_ = 0;
    ++revision_;
    ++clearEpoch_;
}

uint64 RingLogSink::CreatedNanoseconds() const noexcept {
    return createdNanoseconds_;
}

usize RingLogSink::Capacity() const noexcept {
    return capacity_;
}

} // namespace rocks
