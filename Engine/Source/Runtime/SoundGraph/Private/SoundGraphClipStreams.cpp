#include <SoundGraph/SoundGraphClipStreams.h>

#include <Core/Move.h>
#include <Platform/Atomics.h>

// 그래프 인스턴스의 상주 압축 clip 디코더 표다(Docs/Design/AudioSystem 3.57.34절).
namespace rocks::soundgraph {

SoundGraphClipStreams::SoundGraphClipStreams(Allocator& allocator) noexcept
    : allocator_(allocator), owned_(allocator) {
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
                                            const audio::AudioDecoderTable& decoders) noexcept {
    if (!clip.stream) {
        return Result<void>::Success();
    }

    if (!clip.stream->HasAllPayload()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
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
        auto chunks = UniquePtr<audio::ResidentAudioChunkSource>::TryMake(allocator_, view);
        auto ring =
            audio::AudioStreamRing::TryCreate(allocator_, view.Header().channels, RingFrames);
        auto codec = decoders.Create(view.Header().codec, allocator_);
        if (!made || !chunks) {
            return Result<void>::Failure(!made ? made.Error() : chunks.Error());
        }

        if (!ring || !codec) {
            return Result<void>::Failure(!ring ? ring.Error() : codec.Error());
        }

        audio::AudioStreamDecoderDesc desc;
        desc.view = &view;
        desc.chunks = chunks.Value().Get();
        auto decoder = audio::AudioStreamDecoder::TryCreate(allocator_, Move(codec.Value()), desc);
        if (!decoder) {
            return Result<void>::Failure(decoder.Error());
        }

        SoundGraphClipStream& entry = *made.Value();
        entry.clip = &clip;
        entry.node = node;
        entry.data = clip.stream;
        entry.chunks = Move(chunks.Value());
        entry.decoder = Move(decoder.Value());
        entry.ring = Move(ring.Value());
        entry.next = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&head_);
        SoundGraphClipStream* published = made.Value().Get();
        if (auto kept = owned_.TryPushBack(Move(made.Value())); !kept) {
            return kept;
        }

        // 항목을 다 채운 뒤 머리를 바꾼다(AudioRT는 Acquire로 본다).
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

} // namespace rocks::soundgraph
