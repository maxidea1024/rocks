#include <SoundGraph/SoundGraphClipStreams.h>

#include <Audio/AudioStreamService.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>

// 그래프 인스턴스의 압축 clip 디코더 테이블이다(Docs/Design/AudioSystem 3.57.34·3.60.4a절).
namespace rocks::soundgraph {

void SoundGraphClipStream::ReleaseChunks() noexcept {
    decoder->ReleaseChunk();
    if (relay != nullptr) {
        relay->ReleaseUnused();
    }
}

SoundGraphClipStreams::SoundGraphClipStreams(Allocator& allocator) noexcept
    : allocator_(allocator), owned_(allocator) {
}

SoundGraphClipStreams::~SoundGraphClipStreams() noexcept {
    for (const UniquePtr<SoundGraphClipStream>& entry : owned_) {
        if (entry->relay != nullptr) {
            entry->service->RemoveRelay(*entry->relay);
        }
    }
}

Result<void> SoundGraphClipStreams::MakeChunks(SoundGraphClipStream& entry,
                                               SoundGraphClipStreamingHost* host) noexcept {
    const audio::AudioPlatformDataView& view = entry.data->View();
    if (entry.data->HasAllPayload()) {
        auto resident = UniquePtr<audio::ResidentAudioChunkSource>::TryMake(allocator_, view);
        if (!resident) {
            return Result<void>::Failure(resident.Error());
        }

        entry.chunks = Move(resident.Value());
        return Result<void>::Success();
    }

    audio::AudioStreamService* service = host != nullptr ? host->ClipStreamService() : nullptr;
    if (service == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto source = host->OpenClipChunks(allocator_, entry.data);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    auto relay = UniquePtr<audio::AudioChunkRelay>::TryMake(
        allocator_, Move(source.Value()), view.Header().chunkCount, entry.data->Chunk0(),
        &service->WakeSignal());
    if (!relay) {
        return Result<void>::Failure(relay.Error());
    }

    entry.service = service;
    entry.relay = relay.Value().Get();
    entry.chunks = Move(relay.Value());
    return Result<void>::Success();
}

bool SoundGraphClipStreams::IsPrepared(const SoundGraphClip* clip) const noexcept {
    for (const UniquePtr<SoundGraphClipStream>& entry : owned_) {
        if (entry->clip == clip) {
            return true;
        }
    }

    return false;
}

Result<void> SoundGraphClipStreams::Prepare(const SoundGraphClip& clip, Span<const uint32> nodes,
                                            const audio::AudioDecoderTable& decoders,
                                            SoundGraphClipStreamingHost* host) noexcept {
    if (!clip.stream) {
        return Result<void>::Success();
    }

    const audio::AudioPlatformDataView& view = clip.stream->View();
    for (const uint32 node : nodes) {
        bool exists = false;
        for (const UniquePtr<SoundGraphClipStream>& entry : owned_) {
            exists = exists || (entry->clip == &clip && entry->node == node);
        }

        if (exists) {
            continue;
        }

        auto made = UniquePtr<SoundGraphClipStream>::TryMake(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        SoundGraphClipStream& entry = *made.Value();
        entry.clip = &clip;
        entry.node = node;
        entry.data = clip.stream;
        entry.counters = host != nullptr ? &host->ClipStreamCounters() : nullptr;
        if (auto chunks = MakeChunks(entry, host); !chunks) {
            return chunks;
        }

        auto ring =
            audio::AudioStreamRing::TryCreate(allocator_, view.Header().channels, RingFrames);
        auto codec = decoders.Create(view.Header().codec, allocator_);
        if (!ring || !codec) {
            return Result<void>::Failure(!ring ? ring.Error() : codec.Error());
        }

        audio::AudioStreamDecoderDesc desc;
        desc.view = &view;
        desc.chunks = entry.chunks.Get();
        auto decoder = audio::AudioStreamDecoder::TryCreate(allocator_, Move(codec.Value()), desc);
        if (!decoder) {
            return Result<void>::Failure(decoder.Error());
        }

        entry.decoder = Move(decoder.Value());
        entry.ring = Move(ring.Value());
        entry.next = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&head_);
        // 서비스에 넣은 뒤에는 실패하지 않게 자리를 먼저 잡는다.
        if (auto reserved = owned_.TryReserve(owned_.Size() + 1); !reserved) {
            return reserved;
        }

        if (entry.relay != nullptr) {
            if (auto added = entry.service->AddRelay(*entry.relay); !added) {
                return added;
            }
        }

        SoundGraphClipStream* published = made.Value().Get();
        (void)owned_.TryPushBack(Move(made.Value()));

        // 항목을 다 채운 뒤 목록 앞에 넣는다(AudioRT는 Acquire로 본다).
        platform::AtomicStore<platform::MemoryOrder::Release>(&head_, published);
    }

    return Result<void>::Success();
}

SoundGraphClipStream* SoundGraphClipStreams::Find(const SoundGraphClip* clip,
                                                  uint32 node) const noexcept {
    for (SoundGraphClipStream* entry = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&head_);
         entry != nullptr; entry = entry->next) {
        if (entry->clip == clip && entry->node == node) {
            return entry;
        }
    }

    return nullptr;
}

bool SoundGraphClipStreams::Contains(const SoundGraphClipStream* stream) const noexcept {
    for (const SoundGraphClipStream* entry =
             platform::AtomicLoad<platform::MemoryOrder::Acquire>(&head_);
         entry != nullptr; entry = entry->next) {
        if (entry == stream) {
            return true;
        }
    }

    return false;
}

void SoundGraphClipStreams::ReleaseChunks() noexcept {
    for (SoundGraphClipStream* entry = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&head_);
         entry != nullptr; entry = entry->next) {
        entry->ReleaseChunks();
    }
}

} // namespace rocks::soundgraph
