#include <Audio/AudioMixerTypes.h>
#include <Audio/AudioSignalPatchRing.h>
#include <Core/Assert.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>

// 신호 버스 patch 링이다(Docs/Design/AudioSystem 3.57.44절 f7d).
namespace rocks::audio {

Result<UniquePtr<AudioSignalPatchRing>>
AudioSignalPatchRing::TryCreate(Allocator& allocator, uint32 channels,
                                uint32 capacityFrames) noexcept {
    using Made = Result<UniquePtr<AudioSignalPatchRing>>;
    if (channels == 0 || channels > MaxSignalBusChannels || capacityFrames == 0) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<AudioSignalPatchRing>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    AudioSignalPatchRing& ring = *made.Value();
    if (!ring.samples_.TryResize(static_cast<usize>(channels) * capacityFrames)) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (float& sample : ring.samples_) {
        sample = 0.0f;
    }

    ring.channels_ = channels;
    ring.capacity_ = capacityFrames;
    return Made::Success(Move(made.Value()));
}

bool AudioSignalPatchRing::Reserve(uint32 frames, uint64& write) noexcept {
    write = written_;
    const uint64 read = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&read_);
    if (frames > capacity_ - static_cast<uint32>(write - read)) {
        (void)platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&dropped_, 1);
        return false;
    }

    return true;
}

bool AudioSignalPatchRing::Write(const float* const* sources, uint32 sourceChannels,
                                 uint32 frames) noexcept {
    uint64 write = 0;
    if (!Reserve(frames, write)) {
        return false;
    }

    for (uint32 frame = 0; frame < frames; ++frame) {
        float* target = samples_.Data() + ((write + frame) % capacity_) * channels_;
        for (uint32 channel = 0; channel < channels_; ++channel) {
            const float* source = channel < sourceChannels ? sources[channel] : nullptr;
            target[channel] = source != nullptr ? source[frame] : 0.0f;
        }
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&written_, write + frames);
    return true;
}

bool AudioSignalPatchRing::WriteInterleaved(const float* data, uint32 channels,
                                            uint32 frames) noexcept {
    ROCKS_ASSERT(channels == channels_ && (data != nullptr || frames == 0));
    uint64 write = 0;
    if (!Reserve(frames, write)) {
        return false;
    }

    // 링 저장도 interleaved라 frame 단위로 끊어 연속 구간 둘(끝까지·앞부터)로 복사한다.
    const uint32 start = static_cast<uint32>(write % capacity_);
    const uint32 first = frames < capacity_ - start ? frames : capacity_ - start;
    platform::MemoryCopy(samples_.Data() + static_cast<usize>(start) * channels_, data,
                         static_cast<usize>(first) * channels_ * sizeof(float));
    if (first < frames) {
        platform::MemoryCopy(samples_.Data(), data + static_cast<usize>(first) * channels_,
                             static_cast<usize>(frames - first) * channels_ * sizeof(float));
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&written_, write + frames);
    return true;
}

bool AudioSignalPatchRing::WriteSilence(uint32 frames) noexcept {
    return Write(nullptr, 0, frames);
}

uint32 AudioSignalPatchRing::Read(float* const* targets, uint32 targetChannels,
                                  uint32 frames) noexcept {
    const uint64 read = read_;
    const uint64 available = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&written_) - read;
    const uint32 count = available < frames ? static_cast<uint32>(available) : frames;
    for (uint32 frame = 0; frame < count; ++frame) {
        const float* source = samples_.Data() + ((read + frame) % capacity_) * channels_;
        for (uint32 channel = 0; channel < targetChannels; ++channel) {
            targets[channel][frame] = channel < channels_ ? source[channel] : 0.0f;
        }
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&read_, read + count);
    return count;
}

uint32 AudioSignalPatchRing::Discard(uint32 frames) noexcept {
    const uint64 read = read_;
    const uint64 available = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&written_) - read;
    const uint32 count = available < frames ? static_cast<uint32>(available) : frames;
    platform::AtomicStore<platform::MemoryOrder::Release>(&read_, read + count);
    return count;
}

void AudioSignalPatchRing::NoteUnderrun() noexcept {
    (void)platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&underruns_, 1);
}

uint32 AudioSignalPatchRing::AvailableFrames() const noexcept {
    // 읽기 위치를 먼저 읽는다. 쓰기 위치를 먼저 읽으면 그 사이 읽는 쪽이 더 나중에 쓴 frame까지
    // 진행해 차가 음수(uint32 넘침)가 될 수 있다. 이 순서면 written ≥ read이고 차는 용량 이하다.
    const uint64 read = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&read_);
    const uint64 written = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&written_);
    return static_cast<uint32>(written - read);
}

uint64 AudioSignalPatchRing::Dropped() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&dropped_);
}

uint64 AudioSignalPatchRing::Underruns() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&underruns_);
}

} // namespace rocks::audio
