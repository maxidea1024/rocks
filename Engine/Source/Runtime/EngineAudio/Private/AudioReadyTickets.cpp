#include "AudioChunkCache.h"
#include "AudioReadyChunks.h"
#include <Audio/AudioMixer.h>
#include <Audio/AudioStreamDecoder.h>
#include <EngineAudio/AudioEngineSubsystem.h>

// 재생 준비 티켓과 FailIfNotReady 검사다(Docs/Design/AudioSystem 3.12.4·3.46.11절).
namespace rocks {

namespace engine_audio_detail {

// 청크 0(상주)까지 담을 수 있게 하나 더 잡는다.
constexpr uint32 ReadyChunkScratch = MaxReadyTicketChunks + 1;

// playable의 range 청크를 모으고 상주 청크 0을 뺀다. 남은 수가 MaxReadyTicketChunks를 넘으면
// CapacityExceeded다.
Result<uint32> CollectSidecarChunks(const SoundPlayable& playable, uint32 startFrame, uint32 frames,
                                    bool includeNext,
                                    uint32 (&out)[MaxReadyTicketChunks]) noexcept {
    audio::AudioStreamChunkRange range;
    range.startFrame = startFrame;
    range.frames = frames;
    range.loop = playable.looping;
    range.loopBegin = playable.loopBegin;
    range.loopEnd = playable.loopEnd;
    range.includeNext = includeNext;
    uint32 scratch[ReadyChunkScratch] = {};
    auto collected = audio::CollectStreamChunks(playable.stream->View(), range,
                                                Span<uint32>(scratch, ReadyChunkScratch));
    if (!collected) {
        return collected;
    }

    uint32 count = 0;
    for (uint32 at = 0; at < collected.Value(); ++at) {
        if (scratch[at] == 0) {
            continue;
        }

        if (count == MaxReadyTicketChunks) {
            return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
        }

        out[count++] = scratch[at];
    }

    return Result<uint32>::Success(count);
}

// sidecar 형태 스트림 재생인지다(상주 재생은 준비할 것이 없다).
bool IsSidecarPlayable(const SoundPlayable& playable) noexcept {
    return playable.stream && !playable.stream->HasAllPayload();
}

SidecarStart SidecarStartState(const SoundPlayable& playable, uint32 startFrame,
                               const AudioChunkCache& cache) noexcept {
    if (!IsSidecarPlayable(playable)) {
        return SidecarStart::Ready;
    }

    uint32 chunks[MaxReadyTicketChunks] = {};
    auto collected =
        CollectSidecarChunks(playable, startFrame, audio::StreamStartFrames, false, chunks);
    if (!collected) {
        return SidecarStart::Failed;
    }

    SidecarStart state = SidecarStart::Ready;
    for (uint32 at = 0; at < collected.Value(); ++at) {
        if (cache.IsFailed(*playable.stream, chunks[at])) {
            return SidecarStart::Failed;
        }

        if (!cache.IsReady(*playable.stream, chunks[at])) {
            state = SidecarStart::Pending;
        }
    }

    return state;
}

} // namespace engine_audio_detail

uint64 AudioEngineSubsystem::CompletedMixFrame() const noexcept {
    return device_ != nullptr ? device_->Mixer().CompletedMixFrame() : audio::UnsetMixFrame;
}

Result<void> AudioEngineSubsystem::CheckStartReady(const SoundSourceRef& sound,
                                                   uint32 startFrame) const noexcept {
    const SoundPlayable& playable = *sound.Get();
    // 장치 없음(Ignored)·상주 재생은 검사하지 않는다.
    if (control_ == nullptr || chunkCache_ == nullptr ||
        !engine_audio_detail::IsSidecarPlayable(playable)) {
        return Result<void>::Success();
    }

    uint32 chunks[MaxReadyTicketChunks] = {};
    auto collected = engine_audio_detail::CollectSidecarChunks(
        playable, startFrame, audio::StreamStartFrames, false, chunks);
    if (!collected) {
        return Result<void>::Failure(collected.Error());
    }

    for (uint32 at = 0; at < collected.Value(); ++at) {
        if (!chunkCache_->IsReady(*playable.stream, chunks[at])) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    return Result<void>::Success();
}

Result<AudioReadyTicket>
AudioEngineSubsystem::PreparePlayback(const SoundSourceRef& sound, uint32 startFrame,
                                      uint32 preRollFrames,
                                      const AudioReadyOptions& options) noexcept {
    using Made = Result<AudioReadyTicket>;
    if (!accepting_) {
        return Made::Failure(ErrorCode::ShuttingDown);
    }

    const SoundPlayable* playable = sound.Get();
    if (playable == nullptr || startFrame >= playable->FrameCount()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // loop면 시작이 loop 끝 미만이어야 한다(상주 재생도 같은 규칙 — sidecar는 청크 모으기도 본다).
    const bool wholeLoop = playable->loopBegin == 0 && playable->loopEnd == 0;
    const uint32 loopEnd = wholeLoop ? playable->FrameCount() : playable->loopEnd;
    if (playable->looping && startFrame >= loopEnd) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (freeReadyTickets_.IsEmpty()) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 slot = freeReadyTickets_[freeReadyTickets_.Size() - 1];
    GameReadyTicket& ticket = readyTickets_[slot];
    const AudioReadyTicket handle{slot, ticket.generation};
    const bool sceneOwned = options.scene.IsValid();
    if (control_ == nullptr || chunkCache_ == nullptr ||
        (sceneOwned && !IsLiveScene(options.scene))) {
        ticket.state = AudioReadyState::Unavailable;
    } else if (!engine_audio_detail::IsSidecarPlayable(*playable)) {
        ticket.state = AudioReadyState::Ready;
    } else {
        const uint32 frames =
            preRollFrames > audio::StreamStartFrames ? preRollFrames : audio::StreamStartFrames;
        uint32 chunks[MaxReadyTicketChunks] = {};
        auto collected =
            engine_audio_detail::CollectSidecarChunks(*playable, startFrame, frames, true, chunks);
        if (!collected) {
            return Made::Failure(collected.Error());
        }

        ticket.state = AudioReadyState::Pending;
        ticket.data = playable->stream;
        for (uint32 at = 0; at < collected.Value(); ++at) {
            // 준비 읽기는 Normal 우선순위다(재생이 같은 청크를 얻으면 High로 오른다 — 3.46.11절).
            const audio::AudioChunkAcquire acquired =
                chunkCache_->Acquire(ticket.data, chunks[at], audio::AudioChunkUrgency::Prepare);
            if (acquired.status == audio::AudioChunkStatus::Failed) {
                // 얻기 실패는 pin이 없다 — 앞에서 쥔 것도 놓는다.
                ReleaseTicketPins(ticket);
                ticket.state = AudioReadyState::Failed;
                break;
            }

            ticket.chunks[ticket.pinnedCount++] = chunks[at];
        }
    }

    (void)freeReadyTickets_.TryPopBack();
    ticket.live = true;
    ticket.sceneOwned = sceneOwned;
    ticket.scene = options.scene.index;
    ticket.sceneEpoch = options.scene.epoch;
    ticket.deadline = options.deadlineMixFrame;
    return Made::Success(handle);
}

AudioReadyState AudioEngineSubsystem::Query(AudioReadyTicket handle) noexcept {
    GameReadyTicket* ticket = FindReadyTicket(handle);
    if (ticket == nullptr) {
        return AudioReadyState::Cancelled;
    }

    RefreshReadyTicket(*ticket);
    return ticket->state;
}

void AudioEngineSubsystem::RefreshReadyTicket(GameReadyTicket& ticket) noexcept {
    // Pending과 MissedDeadline만 청크를 다시 본다(MissedDeadline도 pin을 쥐므로 실패를 놓아야 한다
    // — 실패 항목에 pin이 남으면 같은 청크의 새 재생이 다시 읽지 못한다).
    if (ticket.state != AudioReadyState::Pending &&
        ticket.state != AudioReadyState::MissedDeadline) {
        return;
    }

    bool allReady = true;
    for (uint32 at = 0; at < ticket.pinnedCount; ++at) {
        const audio::AudioChunkAcquire polled =
            chunkCache_->Poll(*ticket.data, ticket.chunks[at], audio::AudioChunkUrgency::Prepare);
        if (polled.status == audio::AudioChunkStatus::Failed) {
            ReleaseTicketPins(ticket);
            ticket.state = AudioReadyState::Failed;
            return;
        }

        if (polled.status == audio::AudioChunkStatus::Pending) {
            allReady = false;
        }
    }

    if (ticket.state != AudioReadyState::Pending) {
        return;
    }

    if (allReady) {
        ticket.state = AudioReadyState::Ready;
    } else if (ticket.deadline != audio::UnsetMixFrame && CompletedMixFrame() >= ticket.deadline) {
        // 기한을 넘겼다. pin은 해제까지 쥔다(늦게라도 재생할 수 있다).
        ticket.state = AudioReadyState::MissedDeadline;
    }
}

void AudioEngineSubsystem::RefreshReadyTickets() noexcept {
    if (freeReadyTickets_.Size() == readyTickets_.Size()) {
        return;
    }

    for (GameReadyTicket& ticket : readyTickets_) {
        if (ticket.live) {
            RefreshReadyTicket(ticket);
        }
    }
}

void AudioEngineSubsystem::ReleaseReadyTicket(AudioReadyTicket handle) noexcept {
    if (FindReadyTicket(handle) == nullptr) {
        return;
    }

    FreeReadyTicket(handle.slot);
}

AudioEngineSubsystem::GameReadyTicket*
AudioEngineSubsystem::FindReadyTicket(AudioReadyTicket handle) noexcept {
    if (handle.slot >= readyTickets_.Size()) {
        return nullptr;
    }

    GameReadyTicket& ticket = readyTickets_[handle.slot];
    return ticket.live && ticket.generation == handle.generation ? &ticket : nullptr;
}

void AudioEngineSubsystem::ReleaseTicketPins(GameReadyTicket& ticket) noexcept {
    for (uint32 at = 0; at < ticket.pinnedCount; ++at) {
        chunkCache_->Release(*ticket.data, ticket.chunks[at]);
    }

    ticket.pinnedCount = 0;
}

void AudioEngineSubsystem::FreeReadyTicket(uint32 slot) noexcept {
    GameReadyTicket& ticket = readyTickets_[slot];
    ReleaseTicketPins(ticket);
    ticket.data = SharedPtr<const SoundStreamData>{};
    ticket.live = false;
    ticket.state = AudioReadyState::Pending;
    ++ticket.generation;
    if (ticket.generation == 0) {
        ticket.generation = 1;
    }

    (void)freeReadyTickets_.TryPushBack(slot);
}

void AudioEngineSubsystem::ReleaseReadyTickets(const AudioSceneId* scene) noexcept {
    for (uint32 slot = 0; slot < readyTickets_.Size(); ++slot) {
        const GameReadyTicket& ticket = readyTickets_[slot];
        if (!ticket.live) {
            continue;
        }

        if (scene != nullptr && (!ticket.sceneOwned || ticket.scene != scene->index ||
                                 ticket.sceneEpoch != scene->epoch)) {
            continue;
        }

        FreeReadyTicket(slot);
    }
}

} // namespace rocks
