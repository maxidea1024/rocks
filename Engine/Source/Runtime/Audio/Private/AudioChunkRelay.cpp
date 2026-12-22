#include <Audio/AudioChunkRelay.h>

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>

// 청크 전달기다(Docs/Design/AudioSystem 3.60.4a절).
namespace rocks::audio {

using platform::AtomicCompareExchangeStrong;
using platform::AtomicExchange;
using platform::AtomicLoad;
using platform::AtomicStore;
using platform::MemoryOrder;

namespace {

// 미리 읽기 요청의 급함 값이다(그 위는 AudioChunkUrgency + 1).
constexpr uint32 PrefetchUrgency = 0;
// 남길 청크가 없다.
constexpr uint32 NoRelayChunk = NumericLimits<uint32>::Max();

uint32 EncodeUrgency(AudioChunkUrgency urgency) noexcept {
    return static_cast<uint32>(urgency) + 1;
}

} // namespace

AudioChunkRelay::AudioChunkRelay(UniquePtr<AudioChunkSource> source, uint32 chunkCount,
                                 Span<const uint8> firstChunk,
                                 platform::RealtimeWakeSignal* wake) noexcept
    : source_(Move(source)), firstChunk_(firstChunk), wake_(wake), chunkCount_(chunkCount) {
    ROCKS_ASSERT(source_);
}

AudioChunkRelay::~AudioChunkRelay() noexcept {
    // 두 스레드 모두 쓰지 않는다 — 뒤 공급자에서 쥔 것을 놓는다.
    for (Slot& slot : slots_) {
        if (slot.acquired) {
            source_->Release(slot.index);
        }

        if (slot.prefetched) {
            source_->CancelPrefetch(slot.index);
        }
    }
}

AudioChunkRelay::SlotState AudioChunkRelay::StateOf(const Slot& slot) noexcept {
    return static_cast<SlotState>(AtomicLoad<MemoryOrder::Acquire>(&slot.state));
}

AudioChunkRelay::Slot* AudioChunkRelay::Find(uint32 index) noexcept {
    for (Slot& slot : slots_) {
        if (StateOf(slot) != SlotState::Free && slot.index == index) {
            return &slot;
        }
    }

    return nullptr;
}

void AudioChunkRelay::Notify() noexcept {
    AtomicStore<MemoryOrder::Release>(&dirty_, 1u);
    if (wake_ != nullptr) {
        wake_->Signal();
    }
}

void AudioChunkRelay::Drop(Slot& slot) noexcept {
    slot.used = false;
    uint32 expected = static_cast<uint32>(SlotState::Requested);
    // 서비스가 그 사이 결과를 뒀으면 칸은 다시 이쪽 것이다.
    if (!AtomicCompareExchangeStrong<MemoryOrder::AcquireRelease, MemoryOrder::Acquire>(
            &slot.state, expected, static_cast<uint32>(SlotState::Releasing))) {
        AtomicStore<MemoryOrder::Release>(&slot.state, static_cast<uint32>(SlotState::Releasing));
    }

    Notify();
}

void AudioChunkRelay::DropUnused(uint32 keep) noexcept {
    for (Slot& slot : slots_) {
        const SlotState state = StateOf(slot);
        if (state != SlotState::Free && state != SlotState::Releasing && !slot.used &&
            slot.index != keep) {
            Drop(slot);
        }
    }
}

void AudioChunkRelay::Request(uint32 index, uint32 urgency) noexcept {
    for (Slot& slot : slots_) {
        if (StateOf(slot) != SlotState::Free) {
            continue;
        }

        slot.index = index;
        slot.used = false;
        slot.error = ErrorCode::None;
        slot.payload = Span<const uint8>{};
        AtomicStore<MemoryOrder::Relaxed>(&slot.urgency, urgency);
        AtomicStore<MemoryOrder::Release>(&slot.state, static_cast<uint32>(SlotState::Requested));
        Notify();
        return;
    }

    // 낡은 요청·미리 읽기를 돌려준다. 서비스가 비우면 다음 물음이 칸을 얻는다.
    DropUnused(index);
}

AudioChunkAcquire AudioChunkRelay::TryAcquire(uint32 index, AudioChunkUrgency urgency) noexcept {
    AudioChunkAcquire got;
    if (index >= chunkCount_) {
        got.error = ErrorCode::InvalidArgument;
        return got;
    }

    if (index == 0) {
        got.status = AudioChunkStatus::Ready;
        got.payload = firstChunk_;
        return got;
    }

    got.status = AudioChunkStatus::Pending;
    const uint32 wanted = EncodeUrgency(urgency);
    Slot* slot = Find(index);
    if (slot == nullptr) {
        Request(index, wanted);
        return got;
    }

    switch (StateOf(*slot)) {
    case SlotState::Requested:
        if (AtomicLoad<MemoryOrder::Relaxed>(&slot->urgency) < wanted) {
            AtomicStore<MemoryOrder::Relaxed>(&slot->urgency, wanted);
            Notify();
        }

        break;
    case SlotState::Ready:
        slot->used = true;
        got.status = AudioChunkStatus::Ready;
        got.payload = slot->payload;
        break;
    case SlotState::Failed:
        got.status = AudioChunkStatus::Failed;
        got.error = slot->error;
        Drop(*slot);
        break;
    case SlotState::Free:
    case SlotState::Releasing:
        // 놓는 중이다 — 비면 다음 물음이 새로 청한다.
        break;
    }

    return got;
}

void AudioChunkRelay::Release(uint32 index) noexcept {
    if (Slot* slot = Find(index); slot != nullptr) {
        slot->used = false;
    }
}

void AudioChunkRelay::Prefetch(uint32 index) noexcept {
    DropUnused(index);
    if (index != 0 && index < chunkCount_ && Find(index) == nullptr) {
        Request(index, PrefetchUrgency);
    }
}

void AudioChunkRelay::CancelPrefetch(uint32 index) noexcept {
    Slot* slot = Find(index);
    if (slot != nullptr && StateOf(*slot) == SlotState::Requested &&
        AtomicLoad<MemoryOrder::Relaxed>(&slot->urgency) == PrefetchUrgency) {
        Drop(*slot);
    }
}

void AudioChunkRelay::ReleaseUnused() noexcept {
    DropUnused(NoRelayChunk);
}

uint32 AudioChunkRelay::HeldSlots() const noexcept {
    uint32 held = 0;
    for (const Slot& slot : slots_) {
        held += StateOf(slot) != SlotState::Free ? 1u : 0u;
    }

    return held;
}

bool AudioChunkRelay::Service() noexcept {
    // 평소에는 읽기 하나로 끝난다(교환은 바뀌었을 때만).
    const bool changed = AtomicLoad<MemoryOrder::Relaxed>(&dirty_) != 0 &&
                         AtomicExchange<MemoryOrder::Acquire>(&dirty_, 0u) != 0;
    if (!changed && !loading_) {
        return false;
    }

    // 놓기를 먼저 한다(뒤 공급자가 쥐는 수가 칸 수를 넘지 않는다).
    for (Slot& slot : slots_) {
        if (StateOf(slot) != SlotState::Releasing) {
            continue;
        }

        if (slot.acquired) {
            source_->Release(slot.index);
        }

        if (slot.prefetched) {
            source_->CancelPrefetch(slot.index);
        }

        slot.acquired = false;
        slot.prefetched = false;
        AtomicStore<MemoryOrder::Release>(&slot.state, static_cast<uint32>(SlotState::Free));
    }

    loading_ = false;
    for (Slot& slot : slots_) {
        if (StateOf(slot) != SlotState::Requested) {
            continue;
        }

        const uint32 urgency = AtomicLoad<MemoryOrder::Relaxed>(&slot.urgency);
        if (urgency == PrefetchUrgency) {
            // 쓰기 시작할 때 AudioRT가 급함을 올린다.
            if (!slot.prefetched) {
                slot.prefetched = true;
                source_->Prefetch(slot.index);
            }

            continue;
        }

        const AudioChunkAcquire got =
            source_->TryAcquire(slot.index, static_cast<AudioChunkUrgency>(urgency - 1));
        if (got.status == AudioChunkStatus::Pending) {
            slot.acquired = true;
            slot.prefetched = false;
            loading_ = true;
            continue;
        }

        const bool ready = got.status == AudioChunkStatus::Ready;
        // 기다리던 읽기가 실패해도 뒤 공급자의 pin은 남는다 — 칸을 놓을 때 함께 놓는다.
        slot.acquired = ready || slot.acquired;
        slot.prefetched = false;
        slot.payload = got.payload;
        slot.error = got.error;
        uint32 expected = static_cast<uint32>(SlotState::Requested);
        // 그 사이 AudioRT가 버렸으면 Releasing이다. 다음 처리가 놓는다(버리기가 dirty_를 세웠다).
        (void)AtomicCompareExchangeStrong<MemoryOrder::AcquireRelease, MemoryOrder::Acquire>(
            &slot.state, expected,
            static_cast<uint32>(ready ? SlotState::Ready : SlotState::Failed));
    }

    return loading_;
}

} // namespace rocks::audio
