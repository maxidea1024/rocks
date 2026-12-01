#include <Audio/AudioOutputRing.h>

#include <Core/Math/MathUtility.h>

#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>

namespace rocks::audio {

namespace {

using platform::MemoryOrder;

constexpr float Int16Scale = 32767.0f;

// [-1, 1]로 자른다. NaN은 0이다(float→int 변환에 NaN을 넘기지 않는다).
int16 ToInt16(float sample) noexcept {
    float clamped = 0.0f;
    if (sample >= 1.0f) {
        clamped = 1.0f;
    } else if (sample <= -1.0f) {
        clamped = -1.0f;
    } else if (sample > -1.0f) {
        clamped = sample;
    }

    const float scaled = clamped * Int16Scale;
    return static_cast<int16>(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
}

} // namespace

uint32 ChooseOutputBufferCount(uint32 callbackFrames, uint32 blockFrames,
                               uint32 requested) noexcept {
    uint32 count = MinOutputBufferCount;
    if (blockFrames != 0) {
        const uint64 covering = (uint64{callbackFrames} + blockFrames - 1) / blockFrames + 1;
        if (covering > count) {
            count = covering > MaxOutputBufferCount ? MaxOutputBufferCount
                                                    : static_cast<uint32>(covering);
        }
    }

    if (requested > count) {
        count = requested;
    }

    return count > MaxOutputBufferCount ? MaxOutputBufferCount : count;
}

Result<void> AudioOutputRing::Initialize(Allocator& allocator, uint32 bufferCount,
                                         uint32 blockFrames, uint32 channels,
                                         platform::RealtimeWakeSignal* wake) noexcept {
    if (samples_ != nullptr || bufferCount < MinOutputBufferCount ||
        bufferCount > MaxOutputBufferCount || blockFrames == 0 || channels == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 floats = uint64{bufferCount} * blockFrames * channels;
    if (floats > MaxSize / sizeof(float)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto memory = allocator.Allocate(static_cast<usize>(floats) * sizeof(float), alignof(float));
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    samples_ = static_cast<float*>(memory.Value());
    platform::MemoryZero(samples_, static_cast<usize>(floats) * sizeof(float));
    allocator_ = &allocator;
    wake_ = wake;
    bufferCount_ = bufferCount;
    blockFrames_ = blockFrames;
    channels_ = channels;
    deviceChannels_ = channels;
    identityMap_ = true;
    matrixMap_ = false;
    readOffset_ = 0;
    written_.Store<MemoryOrder::Relaxed>(0);
    read_.Store<MemoryOrder::Relaxed>(0);
    underrunFrames_.Store<MemoryOrder::Relaxed>(0);
    underrunCallbacks_.Store<MemoryOrder::Relaxed>(0);
    consumedFrames_.Store<MemoryOrder::Relaxed>(0);
    wakeSignalNanoseconds_.Store<MemoryOrder::Relaxed>(0);
    return Result<void>::Success();
}

void AudioOutputRing::Shutdown() noexcept {
    if (samples_ == nullptr) {
        return;
    }

    if (!allocator_->Deallocate(samples_)) {
        platform::Fatal("AudioOutputRing storage deallocation was refused");
    }

    samples_ = nullptr;
    bufferCount_ = 0;
    deviceChannels_ = 0;
    identityMap_ = true;
}

bool AudioOutputRing::HasFreeSlot() const noexcept {
    return written_.Load<MemoryOrder::Relaxed>() - read_.Load<MemoryOrder::Acquire>() <
           bufferCount_;
}

Span<float> AudioOutputRing::BeginWrite() noexcept {
    const uint64 slot = written_.Load<MemoryOrder::Relaxed>() % bufferCount_;
    const usize blockFloats = static_cast<usize>(blockFrames_) * channels_;
    return Span<float>(samples_ + static_cast<usize>(slot) * blockFloats, blockFloats);
}

void AudioOutputRing::CommitWrite() noexcept {
    written_.Store<MemoryOrder::Release>(written_.Load<MemoryOrder::Relaxed>() + 1);
}

void AudioOutputRing::WriteSilence(const AudioOutputView& view, uint32 firstFrame) noexcept {
    const usize samples = static_cast<usize>(view.frames - firstFrame) * view.channels;
    const usize offset = static_cast<usize>(firstFrame) * view.channels;
    if (view.format == AudioSampleFormat::Float32) {
        platform::MemoryZero(static_cast<float*>(view.data) + offset, samples * sizeof(float));
    } else {
        platform::MemoryZero(static_cast<int16*>(view.data) + offset, samples * sizeof(int16));
    }
}

Result<void> AudioOutputRing::SetDeviceMap(uint32 deviceChannels, Span<const uint8> map) noexcept {
    const usize mapped = deviceChannels < MaxDeviceChannels ? deviceChannels : MaxDeviceChannels;
    if (samples_ == nullptr || deviceChannels == 0 || map.Size() != mapped) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool identity = deviceChannels == channels_;
    for (usize index = 0; index < mapped; ++index) {
        if (map[index] != SilentDeviceChannel && map[index] >= channels_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        identity = identity && map[index] == index;
    }

    for (usize index = 0; index < mapped; ++index) {
        deviceMap_[index] = map[index];
    }

    deviceChannels_ = deviceChannels;
    identityMap_ = identity;
    matrixMap_ = false;
    return Result<void>::Success();
}

Result<void> AudioOutputRing::SetDeviceMatrix(uint32 deviceChannels,
                                              Span<const float> gains) noexcept {
    const usize mapped = deviceChannels < MaxDeviceChannels ? deviceChannels : MaxDeviceChannels;
    if (samples_ == nullptr || deviceChannels == 0 || gains.Size() != mapped * channels_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const float gain : gains) {
        if (!math::IsFinite(gain)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize device = 0; device < MaxDeviceChannels; ++device) {
        for (uint32 channel = 0; channel < MaxOutputChannels; ++channel) {
            deviceGains_[device][channel] =
                device < mapped && channel < channels_ ? gains[device * channels_ + channel] : 0.0f;
        }
    }

    deviceChannels_ = deviceChannels;
    identityMap_ = false;
    matrixMap_ = true;
    return Result<void>::Success();
}

// 링 칸 frames frame을 view의 frame 위치부터 장치 칸 순서로 쓴다.
void AudioOutputRing::CopyFrames(const AudioOutputView& view, const float* source, uint32 frame,
                                 uint32 frames) noexcept {
    const usize count = static_cast<usize>(frames) * channels_;
    if (identityMap_) {
        const usize offset = static_cast<usize>(frame) * channels_;
        if (view.format == AudioSampleFormat::Float32) {
            platform::MemoryCopy(static_cast<float*>(view.data) + offset, source,
                                 count * sizeof(float));
        } else {
            int16* target = static_cast<int16*>(view.data) + offset;
            for (usize index = 0; index < count; ++index) {
                target[index] = ToInt16(source[index]);
            }
        }

        return;
    }

    const uint32 device = deviceChannels_;
    for (uint32 step = 0; step < frames; ++step) {
        const float* in = source + static_cast<usize>(step) * channels_;
        const usize base = static_cast<usize>(frame + step) * device;
        for (uint32 channel = 0; channel < device; ++channel) {
            float value = 0.0f;
            if (matrixMap_) {
                if (channel < MaxDeviceChannels) {
                    for (uint32 input = 0; input < channels_; ++input) {
                        value += deviceGains_[channel][input] * in[input];
                    }
                }
            } else {
                const uint8 from =
                    channel < MaxDeviceChannels ? deviceMap_[channel] : SilentDeviceChannel;
                value = from == SilentDeviceChannel ? 0.0f : in[from];
            }

            if (view.format == AudioSampleFormat::Float32) {
                static_cast<float*>(view.data)[base + channel] = value;
            } else {
                static_cast<int16*>(view.data)[base + channel] = ToInt16(value);
            }
        }
    }
}

void AudioOutputRing::Read(const AudioOutputView& view) noexcept {
    if (view.frames == 0) {
        return;
    }

    if (samples_ == nullptr || view.channels != deviceChannels_) {
        WriteSilence(view, 0);
        underrunFrames_.FetchAdd<MemoryOrder::Relaxed>(view.frames);
        underrunCallbacks_.FetchAdd<MemoryOrder::Relaxed>(1);
        return;
    }

    const usize blockFloats = static_cast<usize>(blockFrames_) * channels_;
    uint64 read = read_.Load<MemoryOrder::Relaxed>();
    const uint64 written = written_.Load<MemoryOrder::Acquire>();
    bool freedBlock = false;
    uint32 frame = 0;
    while (frame < view.frames && read != written) {
        const float* block = samples_ + static_cast<usize>(read % bufferCount_) * blockFloats;
        const uint32 take = view.frames - frame < blockFrames_ - readOffset_
                                ? view.frames - frame
                                : blockFrames_ - readOffset_;
        const float* source = block + static_cast<usize>(readOffset_) * channels_;
        CopyFrames(view, source, frame, take);

        frame += take;
        readOffset_ += take;
        if (readOffset_ == blockFrames_) {
            readOffset_ = 0;
            ++read;
            // 칸을 다 읽었다: 생산자가 이 칸을 다시 쓸 수 있다.
            read_.Store<MemoryOrder::Release>(read);
            freedBlock = true;
        }
    }

    consumedFrames_.FetchAdd<MemoryOrder::Relaxed>(view.frames);
    if (frame < view.frames) {
        WriteSilence(view, frame);
        underrunFrames_.FetchAdd<MemoryOrder::Relaxed>(view.frames - frame);
        underrunCallbacks_.FetchAdd<MemoryOrder::Relaxed>(1);
    }

    if (freedBlock && wake_ != nullptr) {
        // 깨움 지연은 AudioRT가 가져가기 전의 첫 신호부터 잰다(0은 없음 표지라 1 이상으로 쓴다).
        if (wakeSignalNanoseconds_.Load<MemoryOrder::Relaxed>() == 0) {
            const uint64 now = platform::MonotonicNanoseconds();
            wakeSignalNanoseconds_.Store<MemoryOrder::Relaxed>(now != 0 ? now : 1);
        }

        wake_->Signal();
    }
}

void AudioOutputRing::SeedCounters(const AudioOutputRingCounters& counters) noexcept {
    underrunFrames_.Store<MemoryOrder::Relaxed>(counters.underrunFrames);
    underrunCallbacks_.Store<MemoryOrder::Relaxed>(counters.underrunCallbacks);
    consumedFrames_.Store<MemoryOrder::Relaxed>(counters.consumedFrames);
}

AudioOutputRingCounters AudioOutputRing::CountersSnapshot() const noexcept {
    AudioOutputRingCounters counters;
    counters.underrunFrames = underrunFrames_.Load<MemoryOrder::Relaxed>();
    counters.underrunCallbacks = underrunCallbacks_.Load<MemoryOrder::Relaxed>();
    counters.consumedFrames = consumedFrames_.Load<MemoryOrder::Relaxed>();
    return counters;
}

} // namespace rocks::audio
