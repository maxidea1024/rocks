#include "AudioGraphTransmitter.h"

#include <Core/Diagnostics/Log.h>

// 장치 Send·Receive 채널 표다(Docs/Design/AudioSystem 3.57.44절 f7b).
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioGraphTransmit{"AudioSoundGraph"};

} // namespace

GraphTransmitTable::GraphTransmitTable(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<void> GraphTransmitTable::Initialize() noexcept {
    if (!entries_.TryReserve(MaxGraphTransmitChannels)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < MaxGraphTransmitChannels; ++index) {
        if (!entries_.TryPushBack(Entry(allocator_))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<soundgraph::SoundGraphTransmitChannel*>
GraphTransmitTable::Acquire(StringView address, soundgraph::SoundPinType type) noexcept {
    using Acquired = Result<soundgraph::SoundGraphTransmitChannel*>;
    Entry* free = nullptr;
    for (Entry& entry : entries_) {
        if (entry.refs != 0 && entry.type == type && entry.name.View() == address) {
            ++entry.refs;
            return Acquired::Success(&entry.channel);
        }

        free = free == nullptr && entry.refs == 0 ? &entry : free;
    }

    if (free == nullptr) {
        ++rejected_;
        Log::Warning(LogAudioGraphTransmit,
                     "Sound graph send/receive channel table is full ({Count}); address "
                     "'{Address}' is not connected",
                     MaxGraphTransmitChannels, address);
        return Acquired::Failure(ErrorCode::CapacityExceeded);
    }

    if (!free->name.TryAssign(address)) {
        return Acquired::Failure(ErrorCode::OutOfMemory);
    }

    free->type = type;
    free->refs = 1;
    // 빈 칸은 놓일 때 비웠다(AudioRT가 보는 사람이 없다).
    return Acquired::Success(&free->channel);
}

void GraphTransmitTable::Release(soundgraph::SoundGraphTransmitChannel* channel) noexcept {
    for (Entry& entry : entries_) {
        if (&entry.channel != channel) {
            continue;
        }

        ROCKS_ASSERT(entry.refs != 0);
        if (--entry.refs == 0) {
            // 마지막 사용자다 — 다음 주소가 값 없이 시작하게 비운다.
            entry.channel = soundgraph::SoundGraphTransmitChannel{};
            entry.name.Clear();
        }

        return;
    }
}

} // namespace rocks
