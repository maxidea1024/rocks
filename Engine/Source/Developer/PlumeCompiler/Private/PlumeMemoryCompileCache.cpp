#include <PlumeCompiler/PlumeMemoryCompileCache.h>

#include "PlumeCompilerAllocator.h"
#include <Core/Move.h>

namespace rocks {

namespace {

usize MemoryCacheEntryBytes(const PlumeCompileCacheEntry& entry) noexcept {
    return entry.format.Size() + entry.messages.Size();
}

// entry 사본을 out에 만든다.
bool MemoryCacheCopy(const PlumeCompileCacheEntry& entry, PlumeCompileCacheEntry& out) noexcept {
    return out.format.TryAppend(entry.format.View()) &&
           out.messages.TryAppend(entry.messages.View());
}

} // namespace

PlumeMemoryCompileCache::PlumeMemoryCompileCache(usize byteBudget) noexcept
    : byteBudget_(byteBudget), slots_(detail::PlumeCompilerAllocator()) {
}

Result<Optional<PlumeCompileCacheEntry>>
PlumeMemoryCompileCache::Find(const ContentHash& key) noexcept {
    using FindResult = Result<Optional<PlumeCompileCacheEntry>>;
    platform::LockGuard lock(mutex_);
    Slot* slot = slots_.Find(key);
    if (slot == nullptr) {
        return FindResult::Success(Optional<PlumeCompileCacheEntry>());
    }

    PlumeCompileCacheEntry copy;
    if (!MemoryCacheCopy(slot->entry, copy)) {
        return FindResult::Failure(ErrorCode::OutOfMemory);
    }

    slot->use = ++nextUse_;
    return FindResult::Success(Optional<PlumeCompileCacheEntry>(Move(copy)));
}

Result<void> PlumeMemoryCompileCache::Store(const ContentHash& key,
                                            const PlumeCompileCacheEntry& entry) noexcept {
    const usize bytes = MemoryCacheEntryBytes(entry);
    if (bytes > byteBudget_) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 사본은 잠금 밖에서 만든다.
    Slot slot;
    if (!MemoryCacheCopy(entry, slot.entry)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    platform::LockGuard lock(mutex_);
    if (const Slot* existing = slots_.Find(key); existing != nullptr) {
        byteCount_ -= MemoryCacheEntryBytes(existing->entry);
        slots_.Erase(key);
    }

    EvictTo(byteBudget_ - bytes);
    slot.use = ++nextUse_;
    auto inserted = slots_.Insert(key, Move(slot));
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    byteCount_ += bytes;
    return Result<void>::Success();
}

usize PlumeMemoryCompileCache::EntryCount() const noexcept {
    platform::LockGuard lock(mutex_);
    return slots_.Count();
}

usize PlumeMemoryCompileCache::ByteCount() const noexcept {
    platform::LockGuard lock(mutex_);
    return byteCount_;
}

void PlumeMemoryCompileCache::EvictTo(usize budget) noexcept {
    while (byteCount_ > budget) {
        // 쓴 차례 번호가 가장 작은 원소다(가장 오래 안 썼다).
        ContentHash oldest;
        uint64 oldestUse = 0;
        bool found = false;
        slots_.ForEach([&](const ContentHash& key, const Slot& slot) noexcept {
            if (!found || slot.use < oldestUse) {
                oldest = key;
                oldestUse = slot.use;
                found = true;
            }
        });

        if (!found) {
            return;
        }

        const Slot* victim = slots_.Find(oldest);
        byteCount_ -= MemoryCacheEntryBytes(victim->entry);
        slots_.Erase(oldest);
    }
}

} // namespace rocks
