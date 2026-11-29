#include "AudioChunkCache.h"

#include <Core/Assert.h>
#include <Core/Move.h>

// sidecar 청크 캐시다(Docs/Design/AudioSystem 3.46.4·3.46.9절).
namespace rocks {

namespace {

using CacheLock = platform::LockOwner<platform::Mutex>;

// 청크 버퍼 정렬이다(디코더가 읽는 byte — 특별한 정렬 요구는 없다).
constexpr usize ChunkBufferAlignment = 16;

SoundReadPriority PriorityOf(audio::AudioChunkUrgency urgency) noexcept {
    return urgency == audio::AudioChunkUrgency::Starving ? SoundReadPriority::Critical
                                                         : SoundReadPriority::High;
}

audio::AudioChunkAcquire FailedAcquire(ErrorCode error) noexcept {
    audio::AudioChunkAcquire got;
    got.status = audio::AudioChunkStatus::Failed;
    got.error = error;
    return got;
}

// 캐시가 다룰 수 있는 청크인지다(sidecar 형태이고 1 ≤ index < 청크 수).
bool IsCachedChunk(const SoundStreamData& data, uint32 index) noexcept {
    return data.Streamed() && index >= 1 && index < data.View().Header().chunkCount;
}

} // namespace

Result<SharedPtr<AudioChunkCache>>
AudioChunkCache::TryCreate(Allocator& allocator, uint64 limitBytes,
                           platform::RealtimeWakeSignal* wake) noexcept {
    using Made = Result<SharedPtr<AudioChunkCache>>;
    if (limitBytes == 0) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    return SharedPtr<AudioChunkCache>::TryMake(allocator, allocator, limitBytes, wake);
}

AudioChunkCache::AudioChunkCache(Allocator& allocator, uint64 limitBytes,
                                 platform::RealtimeWakeSignal* wake) noexcept
    : allocator_(allocator), wake_(wake) {
    stats_.limitBytes = limitBytes;
}

AudioChunkCache::~AudioChunkCache() noexcept {
    Shutdown();
}

AudioChunkCache::Entry* AudioChunkCache::Find(uint64 serial, uint32 index) noexcept {
    for (Entry* entry = head_; entry != nullptr; entry = entry->next) {
        if (entry->serial == serial && entry->index == index) {
            return entry;
        }
    }

    return nullptr;
}

bool AudioChunkCache::IsRemovable(const Entry& entry) const noexcept {
    return !entry.submitting && entry.completed && entry.ioPins == 0 && entry.usePins == 0 &&
           entry.prefetchPins == 0;
}

void AudioChunkCache::Unlink(Entry& entry) noexcept {
    Entry** link = &head_;
    while (*link != nullptr && *link != &entry) {
        link = &(*link)->next;
    }

    if (*link == &entry) {
        *link = entry.next;
        entry.next = nullptr;
        --stats_.entries;
    }
}

void AudioChunkCache::UpdateOvercommit() noexcept {
    stats_.overcommitBytes =
        stats_.usedBytes > stats_.limitBytes ? stats_.usedBytes - stats_.limitBytes : 0;
}

void AudioChunkCache::Discharge(Entry& entry) noexcept {
    if (entry.charged) {
        entry.charged = false;
        stats_.usedBytes -= entry.bytes;
        UpdateOvercommit();
    }
}

void AudioChunkCache::Remove(Entry& entry, Graveyard& graveyard) noexcept {
    Unlink(entry);
    Discharge(entry);
    entry.next = graveyard.entries;
    graveyard.entries = &entry;
}

void AudioChunkCache::Collect(Entry& entry, Graveyard& graveyard) noexcept {
    // Ready는 pin이 없어도 캐시에 남는다(LRU 내보내기가 지운다). 실패만 바로 지운다 — 다음 재생이
    // 다시 읽는다.
    if (entry.state == EntryState::Failed && IsRemovable(entry)) {
        Remove(entry, graveyard);
    }
}

void AudioChunkCache::Evict(uint64 needed, Graveyard& graveyard) noexcept {
    while (stats_.usedBytes + needed > stats_.limitBytes) {
        Entry* oldest = nullptr;
        for (Entry* entry = head_; entry != nullptr; entry = entry->next) {
            if (entry->state == EntryState::Ready && IsRemovable(*entry) &&
                (oldest == nullptr || entry->lastUse < oldest->lastUse)) {
                oldest = entry;
            }
        }

        if (oldest == nullptr) {
            return;
        }

        ++stats_.evictions;
        Remove(*oldest, graveyard);
    }
}

AudioChunkCache::Entry* AudioChunkCache::Insert(const SoundStreamData& data, uint32 index,
                                                bool overcommit, ErrorCode& failure,
                                                Graveyard& graveyard) noexcept {
    const audio::AudioChunkEntry chunk = data.View().Chunk(index);
    Evict(chunk.payloadBytes, graveyard);
    if (stats_.usedBytes + chunk.payloadBytes > stats_.limitBytes && !overcommit) {
        ++stats_.denials;
        failure = ErrorCode::CapacityExceeded;
        return nullptr;
    }

    auto storage = allocator_.Allocate(sizeof(Entry), alignof(Entry));
    if (!storage) {
        failure = ErrorCode::OutOfMemory;
        return nullptr;
    }

    Entry* entry = ConstructAt<Entry>(storage.Value());
    entry->serial = data.Serial();
    entry->index = index;
    entry->payload = data.Streamed();
    entry->offset = chunk.payloadOffset;
    entry->bytes = chunk.payloadBytes;
    entry->submitting = true;
    entry->charged = true;
    entry->owner = this;
    entry->lastUse = ++tick_;
    entry->next = head_;
    head_ = entry;
    ++stats_.entries;
    ++stats_.reads;
    stats_.usedBytes += entry->bytes;
    UpdateOvercommit();
    ++inFlight_;
    ++submitting_;
    return entry;
}

audio::AudioChunkAcquire AudioChunkCache::Describe(const Entry& entry) const noexcept {
    audio::AudioChunkAcquire got;
    switch (entry.state) {
    case EntryState::Ready:
        got.status = audio::AudioChunkStatus::Ready;
        got.payload = Span<const uint8>(entry.buffer, entry.bytes);
        break;
    case EntryState::Loading:
        got.status = audio::AudioChunkStatus::Pending;
        break;
    case EntryState::Failed:
        got.status = audio::AudioChunkStatus::Failed;
        got.error = entry.error;
        break;
    }

    return got;
}

void AudioChunkCache::AfterIo(Entry& entry, Graveyard& graveyard) noexcept {
    if (entry.ioPins == 0 && entry.completed && entry.handle) {
        graveyard.handle = Move(entry.handle);
    }

    Collect(entry, graveyard);
}

void AudioChunkCache::Raise(Entry& entry, SoundReadPriority priority, CacheLock& lock,
                            Graveyard& graveyard) noexcept {
    if (priority <= entry.priority) {
        return;
    }

    entry.priority = priority;
    // 제출 중이면 제출자가 손잡이를 둘 때 올린다. 완료됐으면 할 일이 없다.
    if (!entry.handle || entry.completed || entry.submitting) {
        return;
    }

    // IO 핀이 손잡이를 지킨다(완료가 와도 손잡이 해제를 미룬다 — 3.46.4절).
    ++entry.ioPins;
    SoundPayloadRequest* request = entry.handle.Get();
    lock.Unlock();
    request->SetPriority(priority);
    lock.Lock();
    --entry.ioPins;
    if (entry.submitted < priority) {
        entry.submitted = priority;
    }

    AfterIo(entry, graveyard);
}

void AudioChunkCache::Submit(Entry& entry) noexcept {
    Graveyard graveyard;
    // 제출 중에는 노드가 지워지지 않고 버퍼·payload·범위는 이 스레드만 쓴다(완료는 Read 뒤다).
    ErrorCode failure = ErrorCode::None;
    SoundPayloadRead handle;
    auto storage = allocator_.Allocate(entry.bytes, ChunkBufferAlignment);
    if (!storage) {
        failure = storage.Error();
    } else {
        entry.buffer = static_cast<uint8*>(storage.Value());
        auto read = entry.payload->Read(entry.offset, Span<uint8>(entry.buffer, entry.bytes),
                                        entry.submitted, &AudioChunkCache::OnRead, &entry);
        if (read) {
            handle = Move(read.Value());
        } else {
            failure = read.Error();
        }
    }

    CacheLock lock(mutex_);
    entry.submitting = false;
    --submitting_;
    if (failure != ErrorCode::None) {
        // 즉시 실패(범위·할당·종료): callback이 없다.
        entry.state = EntryState::Failed;
        entry.error = failure;
        entry.completed = true;
        --inFlight_;
        ++stats_.readFailures;
        if (entry.buffer != nullptr) {
            (void)allocator_.Deallocate(entry.buffer);
            entry.buffer = nullptr;
        }

        Discharge(entry);
        Collect(entry, graveyard);
    } else if (!entry.completed) {
        entry.handle = Move(handle);
        // 제출하는 동안 올린 우선순위를 반영한다.
        const SoundReadPriority wanted = entry.priority;
        if (wanted > entry.submitted) {
            entry.priority = entry.submitted;
            Raise(entry, wanted, lock, graveyard);
        }
    } else {
        // Read가 돌아오기 전에 완료가 왔다 — 손잡이는 끝났다(Done·Failed·Cancelled).
        graveyard.handle = Move(handle);
        Collect(entry, graveyard);
    }

    settled_.NotifyAll();
    lock.Unlock();
    Bury(allocator_, graveyard);
}

void AudioChunkCache::OnRead(void* context, ErrorCode error) noexcept {
    Entry& entry = *static_cast<Entry*>(context);
    AudioChunkCache& cache = *entry.owner;
    Allocator& allocator = cache.allocator_;
    Graveyard graveyard;
    {
        CacheLock lock(cache.mutex_);
        entry.completed = true;
        if (error == ErrorCode::None) {
            entry.state = EntryState::Ready;
        } else {
            entry.state = EntryState::Failed;
            entry.error = error;
            // 종료 취소는 실패로 세지 않는다.
            if (error != ErrorCode::Cancelled) {
                ++cache.stats_.readFailures;
            }

            (void)allocator.Deallocate(entry.buffer);
            entry.buffer = nullptr;
            cache.Discharge(entry);
        }

        // 제출 중이면 제출자가, IO 핀이 있으면 마지막 핀을 내리는 쪽이 손잡이를 놓는다.
        if (!entry.submitting) {
            cache.AfterIo(entry, graveyard);
        }
    }

    // callback 안 자기 손잡이 파괴는 허용된다(3.46.3절). 노드는 이미 목록에서 뗐다.
    Bury(allocator, graveyard);
    // 마지막으로 진행 수를 내린다 — 이 뒤로 캐시를 만지지 않는다(Shutdown이 이것을 기다린다).
    CacheLock lock(cache.mutex_);
    --cache.inFlight_;
    if (cache.wake_ != nullptr) {
        cache.wake_->Signal();
    }

    cache.settled_.NotifyAll();
}

void AudioChunkCache::Bury(Allocator& allocator, Graveyard& graveyard) noexcept {
    graveyard.handle.Reset();
    Entry* entry = graveyard.entries;
    graveyard.entries = nullptr;
    while (entry != nullptr) {
        Entry* next = entry->next;
        if (entry->buffer != nullptr) {
            (void)allocator.Deallocate(entry->buffer);
        }

        DestroyAt(entry);
        (void)allocator.Deallocate(entry);
        entry = next;
    }
}

audio::AudioChunkAcquire AudioChunkCache::Acquire(const SoundStreamData& data, uint32 index,
                                                  audio::AudioChunkUrgency urgency) noexcept {
    if (!IsCachedChunk(data, index)) {
        return FailedAcquire(ErrorCode::InvalidArgument);
    }

    Graveyard graveyard;
    audio::AudioChunkAcquire got;
    {
        CacheLock lock(mutex_);
        if (shutDown_) {
            return FailedAcquire(ErrorCode::ShuttingDown);
        }

        const SoundReadPriority priority = PriorityOf(urgency);
        Entry* entry = Find(data.Serial(), index);
        if (entry != nullptr) {
            got = Describe(*entry);
            if (entry->state != EntryState::Failed) {
                ++entry->usePins;
                entry->lastUse = ++tick_;
                if (entry->state == EntryState::Ready) {
                    ++stats_.hits;
                } else {
                    Raise(*entry, priority, lock, graveyard);
                }
            }
        } else {
            // 재생에 필요한 얻기는 상한을 넘어 할당한다(3.46.4절 — 영구 Pending이 없다).
            ErrorCode failure = ErrorCode::None;
            entry = Insert(data, index, true, failure, graveyard);
            if (entry == nullptr) {
                got = FailedAcquire(failure);
            } else {
                ++entry->usePins;
                entry->priority = priority;
                entry->submitted = priority;
                lock.Unlock();
                Bury(allocator_, graveyard);
                Submit(*entry);
                lock.Lock();
                got = Describe(*entry);
                if (entry->state == EntryState::Failed) {
                    --entry->usePins;
                    Collect(*entry, graveyard);
                }
            }
        }
    }

    Bury(allocator_, graveyard);
    return got;
}

audio::AudioChunkAcquire AudioChunkCache::Poll(const SoundStreamData& data, uint32 index,
                                               audio::AudioChunkUrgency urgency) noexcept {
    Graveyard graveyard;
    audio::AudioChunkAcquire got;
    {
        CacheLock lock(mutex_);
        Entry* entry = Find(data.Serial(), index);
        if (entry == nullptr) {
            return FailedAcquire(shutDown_ ? ErrorCode::ShuttingDown : ErrorCode::InvalidArgument);
        }

        got = Describe(*entry);
        if (entry->state == EntryState::Loading) {
            Raise(*entry, PriorityOf(urgency), lock, graveyard);
        } else if (entry->state == EntryState::Ready) {
            entry->lastUse = ++tick_;
        }
    }

    Bury(allocator_, graveyard);
    return got;
}

void AudioChunkCache::Release(const SoundStreamData& data, uint32 index) noexcept {
    Graveyard graveyard;
    {
        CacheLock lock(mutex_);
        Entry* entry = Find(data.Serial(), index);
        if (entry == nullptr || entry->usePins == 0) {
            return;
        }

        --entry->usePins;
        if (entry->state == EntryState::Failed) {
            Collect(*entry, graveyard);
        }

        // 초과 할당 뒤 pin이 풀렸으면 상한 밑으로 다시 내보낸다.
        Evict(0, graveyard);
    }

    Bury(allocator_, graveyard);
}

bool AudioChunkCache::Prefetch(const SoundStreamData& data, uint32 index, bool pin) noexcept {
    if (!IsCachedChunk(data, index)) {
        return false;
    }

    Graveyard graveyard;
    bool pinned = false;
    {
        CacheLock lock(mutex_);
        if (shutDown_) {
            return false;
        }

        Entry* entry = Find(data.Serial(), index);
        if (entry != nullptr) {
            if (entry->state != EntryState::Failed) {
                entry->lastUse = ++tick_;
                if (pin) {
                    ++entry->prefetchPins;
                    pinned = true;
                }
            }
        } else {
            // 미리 읽기는 상한을 넘지 않는다(denials).
            ErrorCode failure = ErrorCode::None;
            entry = Insert(data, index, false, failure, graveyard);
            if (entry != nullptr) {
                entry->prefetchPins += pin ? 1u : 0u;
                lock.Unlock();
                Bury(allocator_, graveyard);
                Submit(*entry);
                lock.Lock();
                pinned = pin;
                if (pin && entry->state == EntryState::Failed) {
                    --entry->prefetchPins;
                    pinned = false;
                    Collect(*entry, graveyard);
                }
            }
        }
    }

    Bury(allocator_, graveyard);
    return pinned;
}

audio::AudioChunkAcquire
AudioChunkCache::ConvertPrefetch(const SoundStreamData& data, uint32 index,
                                 audio::AudioChunkUrgency urgency) noexcept {
    Graveyard graveyard;
    audio::AudioChunkAcquire got;
    {
        CacheLock lock(mutex_);
        Entry* entry = Find(data.Serial(), index);
        if (entry == nullptr || entry->prefetchPins == 0) {
            return FailedAcquire(shutDown_ ? ErrorCode::ShuttingDown : ErrorCode::InvalidArgument);
        }

        --entry->prefetchPins;
        got = Describe(*entry);
        if (entry->state == EntryState::Failed) {
            Collect(*entry, graveyard);
        } else {
            ++entry->usePins;
            entry->lastUse = ++tick_;
            if (entry->state == EntryState::Ready) {
                ++stats_.hits;
            } else {
                Raise(*entry, PriorityOf(urgency), lock, graveyard);
            }
        }
    }

    Bury(allocator_, graveyard);
    return got;
}

void AudioChunkCache::ReleasePrefetch(const SoundStreamData& data, uint32 index) noexcept {
    Graveyard graveyard;
    {
        CacheLock lock(mutex_);
        Entry* entry = Find(data.Serial(), index);
        if (entry == nullptr || entry->prefetchPins == 0) {
            return;
        }

        --entry->prefetchPins;
        if (entry->state == EntryState::Failed) {
            Collect(*entry, graveyard);
        }

        Evict(0, graveyard);
    }

    Bury(allocator_, graveyard);
}

void AudioChunkCache::Shutdown() noexcept {
    Graveyard graveyard;
    CacheLock lock(mutex_);
    shutDown_ = true;
    // 진행 읽기를 하나씩 취소한다(Cancel은 callback을 그 자리에서 줄 수 있어 잠금 밖에서 부른다).
    bool cancelled = true;
    while (cancelled) {
        cancelled = false;
        for (Entry* entry = head_; entry != nullptr; entry = entry->next) {
            if (!entry->handle || entry->completed || entry->cancelRequested) {
                continue;
            }

            entry->cancelRequested = true;
            ++entry->ioPins;
            SoundPayloadRequest* request = entry->handle.Get();
            lock.Unlock();
            request->Cancel();
            lock.Lock();
            --entry->ioPins;
            AfterIo(*entry, graveyard);
            lock.Unlock();
            Bury(allocator_, graveyard);
            lock.Lock();
            cancelled = true;
            break;
        }
    }

    lock.Unlock();
    // 모든 callback과 제출자가 돌아올 때까지 기다린다(명시 gate — 시간 대기 없음). 대기는 정적
    // 분석이 따라가는 LockGuard로 잡는다(LockOwner는 분석 밖이다).
    {
        platform::LockGuard settle(mutex_);
        while (inFlight_ != 0 || submitting_ != 0) {
            (void)settled_.Wait(mutex_);
        }

        // 남은 노드는 모두 끝났다 — pin과 상관없이 놓는다(재생 작업은 이미 회수됐다).
        // 손잡이는 모두 끝났다(Done·Failed·Cancelled) — 노드와 함께 놓는다.
        while (head_ != nullptr) {
            Entry* entry = head_;
            // 계약: 다른 호출자가 모두 멈췄다(Shutdown 주석) — 손잡이를 지키는 IO 핀·제출자가 없다.
            ROCKS_ASSERT(entry->ioPins == 0 && !entry->submitting);
            head_ = entry->next;
            entry->next = graveyard.entries;
            graveyard.entries = entry;
        }

        stats_.entries = 0;
        stats_.usedBytes = 0;
        stats_.overcommitBytes = 0;
    }

    Bury(allocator_, graveyard);
}

AudioChunkCacheStats AudioChunkCache::Stats() const noexcept {
    CacheLock lock(mutex_);
    return stats_;
}

CachedAudioChunkSource::CachedAudioChunkSource(SharedPtr<AudioChunkCache> cache,
                                               SharedPtr<const SoundStreamData> data) noexcept
    : cache_(Move(cache)), data_(Move(data)) {
}

CachedAudioChunkSource::~CachedAudioChunkSource() noexcept {
    for (Held& held : held_) {
        if (!held.used && !held.prefetch) {
            continue;
        }

        if (held.prefetch) {
            cache_->ReleasePrefetch(*data_, held.index);
        } else {
            cache_->Release(*data_, held.index);
        }

        held = Held{};
    }
}

CachedAudioChunkSource::Held* CachedAudioChunkSource::FindHeld(uint32 index) noexcept {
    for (Held& held : held_) {
        if ((held.used || held.prefetch) && held.index == index) {
            return &held;
        }
    }

    return nullptr;
}

bool CachedAudioChunkSource::AddHeld(uint32 index, bool prefetch) noexcept {
    for (Held& held : held_) {
        if (!held.used && !held.prefetch) {
            held.index = index;
            held.prefetch = prefetch;
            held.used = !prefetch;
            return true;
        }
    }

    return false;
}

void CachedAudioChunkSource::RemoveHeld(Held& held) noexcept {
    held = Held{};
}

audio::AudioChunkAcquire
CachedAudioChunkSource::TryAcquire(uint32 index, audio::AudioChunkUrgency urgency) noexcept {
    const SoundStreamData& data = *data_;
    if (index >= data.View().Header().chunkCount) {
        return FailedAcquire(ErrorCode::InvalidArgument);
    }

    // 청크 0은 상주한다(UE zeroth chunk — 첫 음에 IO가 없다).
    if (index == 0) {
        audio::AudioChunkAcquire got;
        got.status = audio::AudioChunkStatus::Ready;
        got.payload = data.Chunk0();
        return got;
    }

    Held* held = FindHeld(index);
    if (held != nullptr && held->used) {
        return cache_->Poll(data, index, urgency);
    }

    if (held != nullptr) {
        const audio::AudioChunkAcquire got = cache_->ConvertPrefetch(data, index, urgency);
        if (got.status == audio::AudioChunkStatus::Failed) {
            RemoveHeld(*held);
        } else {
            held->prefetch = false;
            held->used = true;
        }

        return got;
    }

    const audio::AudioChunkAcquire got = cache_->Acquire(data, index, urgency);
    if (got.status != audio::AudioChunkStatus::Failed && !AddHeld(index, false)) {
        // 기록 칸이 모자라다(디코더가 동시에 쥐는 청크는 MaxHeldPins보다 적다 — 계약 위반이라 크게
        // 알린다).
        ROCKS_ASSERT(false);
        cache_->Release(data, index);
        return FailedAcquire(ErrorCode::CapacityExceeded);
    }

    return got;
}

void CachedAudioChunkSource::Release(uint32 index) noexcept {
    if (index == 0) {
        return;
    }

    Held* held = FindHeld(index);
    if (held != nullptr && held->used) {
        cache_->Release(*data_, index);
        RemoveHeld(*held);
    }
}

void CachedAudioChunkSource::Prefetch(uint32 index) noexcept {
    if (index == 0 || index >= data_->View().Header().chunkCount || FindHeld(index) != nullptr) {
        return;
    }

    // 작업마다 미리 읽기 pin은 하나다(앞 것을 놓는다).
    for (Held& held : held_) {
        if (held.prefetch) {
            cache_->ReleasePrefetch(*data_, held.index);
            RemoveHeld(held);
        }
    }

    if (cache_->Prefetch(*data_, index, true) && !AddHeld(index, true)) {
        cache_->ReleasePrefetch(*data_, index);
    }
}

} // namespace rocks
