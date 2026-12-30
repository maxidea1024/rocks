#include <Audio/AudioStreamDecoder.h>

#include <Audio/AudioMixerTypes.h>
#include <Core/Assert.h>
#include <Core/Move.h>

// 스트림 생산자다(Docs/Design/AudioSystem 3.40.2절).
namespace rocks::audio {

namespace {

// 유효 frame을 담은 청크 번호다(없으면 chunkCount).
uint32 FindChunkOfFrame(const AudioPlatformDataView& view, uint64 effectiveFrame) noexcept {
    const AudioPlatformDataHeader& header = view.Header();
    const uint64 codecFrame = effectiveFrame + header.encoderDelay;
    for (uint32 index = 0; index < header.chunkCount; ++index) {
        const AudioChunkEntry chunk = view.Chunk(index);
        if (codecFrame >= chunk.firstFrame && codecFrame - chunk.firstFrame < chunk.frameCount) {
            return index;
        }
    }

    return header.chunkCount;
}

// 청크 index의 끝 유효 frame(다음 청크의 첫 유효 frame)이다.
uint64 ChunkEndFrame(const AudioPlatformDataView& view, uint32 index) noexcept {
    const AudioChunkEntry chunk = view.Chunk(index);
    return chunk.firstFrame + chunk.frameCount - view.Header().encoderDelay;
}

// out 앞 count개에 없으면 덧붙인다. 넘치면 false다.
bool AppendChunk(Span<uint32> out, uint32& count, uint32 index) noexcept {
    for (uint32 at = 0; at < count; ++at) {
        if (out[at] == index) {
            return true;
        }
    }

    if (count == out.Size()) {
        return false;
    }

    out[count++] = index;
    return true;
}

} // namespace

Result<uint32> CollectStreamChunks(const AudioPlatformDataView& view,
                                   const AudioStreamChunkRange& range, Span<uint32> out) noexcept {
    using Collected = Result<uint32>;
    const AudioPlatformDataHeader& header = view.Header();
    const uint64 frames = header.frames;
    const bool wholeLoop = range.loopBegin == 0 && range.loopEnd == 0;
    const uint64 loopBegin = wholeLoop ? 0 : range.loopBegin;
    const uint64 loopEnd = wholeLoop ? frames : range.loopEnd;
    if (header.channels == 0 || header.channels > MaxStreamChannels || range.startFrame >= frames ||
        (!wholeLoop && !(range.loopBegin < range.loopEnd && range.loopEnd <= frames)) ||
        (range.loop && range.startFrame >= loopEnd)) {
        return Collected::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 segmentEnd = range.loop ? loopEnd : frames;
    uint64 cursor = range.startFrame;
    uint64 left = range.frames;
    // loop 구간을 한 바퀴 넘게 보면 같은 청크만 되풀이한다 — 한 바퀴로 자른다.
    if (range.loop) {
        const uint64 lap = (segmentEnd - cursor) + (loopEnd - loopBegin);
        left = left < lap ? left : lap;
    }

    uint32 count = 0;
    uint64 lastEnd = cursor;
    bool visited = false;
    while (left > 0) {
        const uint32 index = FindChunkOfFrame(view, cursor);
        if (index == header.chunkCount) {
            return Collected::Failure(ErrorCode::CorruptData);
        }

        if (!AppendChunk(out, count, index)) {
            return Collected::Failure(ErrorCode::CapacityExceeded);
        }

        visited = true;
        lastEnd = ChunkEndFrame(view, index);
        const uint64 stop = lastEnd < segmentEnd ? lastEnd : segmentEnd;
        const uint64 step = stop - cursor < left ? stop - cursor : left;
        left -= step;
        cursor += step;
        if (cursor >= segmentEnd) {
            if (!range.loop) {
                break;
            }

            cursor = loopBegin;
        }
    }

    if (!range.includeNext || !visited) {
        return Collected::Success(count);
    }

    // 마지막 청크 다음 청크다(loop면 구간 끝에서 감고, non-loop 끝이면 없다).
    uint64 next = lastEnd < segmentEnd ? lastEnd : segmentEnd;
    if (next >= segmentEnd) {
        if (!range.loop) {
            return Collected::Success(count);
        }

        next = loopBegin;
    }

    const uint32 index = FindChunkOfFrame(view, next);
    if (index == header.chunkCount) {
        return Collected::Failure(ErrorCode::CorruptData);
    }

    if (!AppendChunk(out, count, index)) {
        return Collected::Failure(ErrorCode::CapacityExceeded);
    }

    return Collected::Success(count);
}

Result<UniquePtr<AudioStreamDecoder>>
AudioStreamDecoder::TryCreate(Allocator& allocator, UniquePtr<AudioDecoder> decoder,
                              const AudioStreamDecoderDesc& desc) noexcept {
    using Made = Result<UniquePtr<AudioStreamDecoder>>;
    if (desc.view == nullptr || desc.chunks == nullptr || !decoder) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const AudioPlatformDataHeader& header = desc.view->Header();
    const uint64 frames = header.frames;
    const bool wholeLoop = desc.loopBegin == 0 && desc.loopEnd == 0;
    const uint64 loopEnd = wholeLoop ? frames : desc.loopEnd;
    if (header.channels == 0 || header.channels > MaxStreamChannels || desc.startFrame >= frames ||
        (!wholeLoop && !(desc.loopBegin < desc.loopEnd && desc.loopEnd <= frames)) ||
        (desc.loop && desc.startFrame >= loopEnd)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (auto opened = decoder->Open(header, desc.view->CodecHeader()); !opened) {
        return Made::Failure(opened.Error());
    }

    auto made = UniquePtr<AudioStreamDecoder>::TryMake(allocator, allocator, Move(decoder), desc);
    if (!made) {
        return Made::Failure(made.Error());
    }

    AudioStreamDecoder& stream = *made.Value();
    const uint32 unitFrames = stream.decoder_->MaxFramesPerCall();
    if (auto resized = stream.scratch_.TryResize(static_cast<usize>(unitFrames) * header.channels);
        !resized) {
        return Made::Failure(resized.Error());
    }

    stream.unit_.channelCount = header.channels;
    stream.unit_.frameCount = unitFrames;
    for (uint32 channel = 0; channel < header.channels; ++channel) {
        stream.unit_.channels[channel] =
            stream.scratch_.Data() + static_cast<usize>(channel) * unitFrames;
    }

    return made;
}

AudioStreamDecoder::AudioStreamDecoder(Allocator& allocator, UniquePtr<AudioDecoder> decoder,
                                       const AudioStreamDecoderDesc& desc) noexcept
    : decoder_(Move(decoder)), desc_(desc), header_(desc.view->Header()), scratch_(allocator),
      effective_(desc.startFrame) {
    const bool wholeLoop = desc.loopBegin == 0 && desc.loopEnd == 0;
    loopBegin_ = wholeLoop ? 0 : desc.loopBegin;
    loopEnd_ = wholeLoop ? static_cast<uint32>(header_.frames) : desc.loopEnd;
}

AudioStreamDecoder::~AudioStreamDecoder() noexcept {
    ReleaseChunk();
}

Result<void> AudioStreamDecoder::Restart(uint32 startFrame, bool loop, uint32 loopBegin,
                                         uint32 loopEnd) noexcept {
    const uint64 frames = header_.frames;
    const bool wholeLoop = loopBegin == 0 && loopEnd == 0;
    const uint64 end = wholeLoop ? frames : loopEnd;
    if (startFrame >= frames || (!wholeLoop && !(loopBegin < loopEnd && loopEnd <= frames)) ||
        (loop && startFrame >= end)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReleaseChunk();
    desc_.startFrame = startFrame;
    desc_.loop = loop;
    desc_.loopBegin = loopBegin;
    desc_.loopEnd = loopEnd;
    loopBegin_ = wholeLoop ? 0 : loopBegin;
    loopEnd_ = wholeLoop ? static_cast<uint32>(frames) : loopEnd;
    effective_ = startFrame;
    codecCursor_ = 0;
    pendingOffset_ = 0;
    pendingFrames_ = 0;
    finished_ = false;
    return Result<void>::Success();
}

uint64 AudioStreamDecoder::SegmentEnd() const noexcept {
    return desc_.loop ? loopEnd_ : header_.frames;
}

void AudioStreamDecoder::ReleaseChunk() noexcept {
    if (chunkOpen_) {
        desc_.chunks->Release(chunkIndex_);
        chunkOpen_ = false;
    }

    awaitingNext_ = false;
}

void AudioStreamDecoder::Fail(AudioStreamRing& ring) noexcept {
    ring.MarkFailed();
    finished_ = true;
    pendingFrames_ = 0;
    ReleaseChunk();
}

uint32 AudioStreamDecoder::ChunkOf(uint64 codecFrame) const noexcept {
    const AudioPlatformDataView& view = *desc_.view;
    uint32 index = 0;
    while (index < header_.chunkCount) {
        const AudioChunkEntry chunk = view.Chunk(index);
        if (codecFrame >= chunk.firstFrame && codecFrame - chunk.firstFrame < chunk.frameCount) {
            break;
        }

        ++index;
    }

    return index;
}

bool AudioStreamDecoder::AwaitsOtherChunk(uint32 frame) const noexcept {
    if (finished_ || (chunkOpen_ && !awaitingNext_)) {
        return false;
    }

    const uint32 awaited =
        chunkOpen_ ? chunkIndex_ + 1 : ChunkOf(effective_ + header_.encoderDelay);
    return ChunkOf(static_cast<uint64>(frame) + header_.encoderDelay) != awaited;
}

void AudioStreamDecoder::PrefetchAfter(uint32 index) noexcept {
    uint32 next = index + 1;
    // loop: 다음 청크가 loop 끝(codec frame) 이상에서 시작하면 loop 시작 청크로 감는다.
    if (desc_.loop &&
        (next >= header_.chunkCount || desc_.view->Chunk(next).firstFrame >=
                                           static_cast<uint64>(loopEnd_) + header_.encoderDelay)) {
        next = ChunkOf(static_cast<uint64>(loopBegin_) + header_.encoderDelay);
    }

    if (next < header_.chunkCount && next != index) {
        desc_.chunks->Prefetch(next);
    }
}

bool AudioStreamDecoder::OpenAtCursor(AudioStreamRing& ring, AudioChunkUrgency urgency) noexcept {
    const uint64 target = effective_ + header_.encoderDelay;
    const AudioPlatformDataView& view = *desc_.view;
    const uint32 index = ChunkOf(target);
    // 청크 표가 codec frame 전체를 덮는다(Parse가 확인한다) — 못 찾으면 손상이다.
    if (index == header_.chunkCount) {
        Fail(ring);
        return false;
    }

    const AudioChunkAcquire got = desc_.chunks->TryAcquire(index, urgency);
    if (got.status == AudioChunkStatus::Pending) {
        return false;
    }

    if (got.status == AudioChunkStatus::Failed) {
        Fail(ring);
        return false;
    }

    chunkOpen_ = true;
    chunkIndex_ = index;
    if (auto begun = decoder_->BeginChunk(view.Chunk(index), got.payload, target); !begun) {
        Fail(ring);
        return false;
    }

    codecCursor_ = target;
    awaitingNext_ = false;
    PrefetchAfter(index);
    return true;
}

bool AudioStreamDecoder::ContinueNextChunk(AudioStreamRing& ring,
                                           AudioChunkUrgency urgency) noexcept {
    const uint32 next = chunkIndex_ + 1;
    // 데이터가 구간 끝 전에 끝났다(청크 표·frame 수 불일치).
    if (next >= header_.chunkCount) {
        Fail(ring);
        return false;
    }

    const AudioChunkAcquire got = desc_.chunks->TryAcquire(next, urgency);
    if (got.status == AudioChunkStatus::Pending) {
        return false;
    }

    if (got.status == AudioChunkStatus::Failed) {
        Fail(ring);
        return false;
    }

    desc_.chunks->Release(chunkIndex_);
    chunkIndex_ = next;
    if (auto continued = decoder_->ContinueChunk(desc_.view->Chunk(next), got.payload);
        !continued) {
        Fail(ring);
        return false;
    }

    awaitingNext_ = false;
    PrefetchAfter(next);
    return true;
}

bool AudioStreamDecoder::FlushPending(AudioStreamRing& ring) noexcept {
    const uint32 writable = ring.WritableFrames();
    const uint32 frames = pendingFrames_ < writable ? pendingFrames_ : writable;
    if (frames == 0) {
        return false;
    }

    PlanarConstView view;
    view.channelCount = header_.channels;
    view.frameCount = frames;
    for (uint32 channel = 0; channel < header_.channels; ++channel) {
        view.channels[channel] = unit_.channels[channel] + pendingOffset_;
    }

    // 비유한 표본이면 링이 스스로 Failed가 된다.
    if (auto written = ring.Write(view); !written) {
        Fail(ring);
        return false;
    }

    pendingOffset_ += frames;
    pendingFrames_ -= frames;
    effective_ += frames;
    return pendingFrames_ == 0;
}

void AudioStreamDecoder::Pump(AudioStreamRing& ring) noexcept {
    if (finished_) {
        return;
    }

    ROCKS_ASSERT(ring.ChannelCount() == header_.channels);
    // 시작한 voice의 링이 굶음 수위 밑이면 굶는 중이다(아직 없는 청크를 Critical로 청한다).
    const AudioChunkUrgency urgency =
        ring.HasConsumed() && ring.ReadableFrames() < StreamStarvingFrames
            ? AudioChunkUrgency::Starving
            : AudioChunkUrgency::Playback;
    while (true) {
        if (pendingFrames_ > 0 && !FlushPending(ring)) {
            return;
        }

        // 구간 끝: non-loop면 끝 상태, loop면 남은 단위 PCM을 버리고 loop 시작에서 다시 연다.
        if (effective_ >= SegmentEnd()) {
            if (!desc_.loop) {
                ring.MarkEnded();
                finished_ = true;
                ReleaseChunk();
                return;
            }

            ReleaseChunk();
            pendingFrames_ = 0;
            effective_ = loopBegin_;
        }

        if (ring.WritableFrames() == 0) {
            return;
        }

        if (!chunkOpen_ && !OpenAtCursor(ring, urgency)) {
            return;
        }

        if (awaitingNext_ && !ContinueNextChunk(ring, urgency)) {
            return;
        }

        auto written = decoder_->DecodeNext(unit_);
        if (!written) {
            Fail(ring);
            return;
        }

        const AudioChunkEntry chunk = desc_.view->Chunk(chunkIndex_);
        const uint64 chunkEnd = chunk.firstFrame + chunk.frameCount;
        const uint32 count = written.Value();
        if (count == 0) {
            // 디코더가 청크 frame 수만큼 정확히 내야 한다(DecodeAudioPlatformData와 같은 규칙).
            if (codecCursor_ != chunkEnd) {
                Fail(ring);
                return;
            }

            awaitingNext_ = true;
            continue;
        }

        if (count > chunkEnd - codecCursor_) {
            Fail(ring);
            return;
        }

        // codec frame [codecCursor_, +count)의 유효 구간 [effective_, 구간 끝)만 남긴다. 디코드는
        // 늘 다음에 쓸 유효 frame의 codec frame부터 열리므로 단위 첫 frame = effective_이다.
        if (codecCursor_ < header_.encoderDelay ||
            codecCursor_ - header_.encoderDelay != effective_) {
            Fail(ring);
            return;
        }

        codecCursor_ += count;

        const uint64 remaining = SegmentEnd() - effective_;
        pendingOffset_ = 0;
        pendingFrames_ = static_cast<uint32>(remaining < count ? remaining : count);
    }
}

AudioChunkAcquire ResidentAudioChunkSource::TryAcquire(uint32 index,
                                                       AudioChunkUrgency urgency) noexcept {
    (void)urgency;
    AudioChunkAcquire got;
    if (index >= view_.Header().chunkCount || !view_.HasAllPayload()) {
        got.status = AudioChunkStatus::Failed;
        got.error = ErrorCode::InvalidArgument;
        return got;
    }

    got.status = AudioChunkStatus::Ready;
    got.payload = view_.ChunkPayload(index);
    return got;
}

} // namespace rocks::audio
