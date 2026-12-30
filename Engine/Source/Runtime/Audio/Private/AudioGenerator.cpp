#include <Audio/AudioGenerator.h>

#include <Audio/AudioFormat.h>
#include <Audio/AudioMixerTypes.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>

// 절차 원본 생성기와 PCM 큐다(Docs/Design/AudioSystem 3.57.8·3.57.11절).
namespace rocks::audio {

namespace {

// PCM 큐를 원본으로 쓰는 생성기다(재생 하나).
class PcmQueueGenerator final : public AudioGenerator {
public:
    explicit PcmQueueGenerator(SharedPtr<AudioPcmQueue> queue) noexcept : queue_(Move(queue)) {
        queue_->SetConsumer(true);
    }

    ~PcmQueueGenerator() override {
        queue_->SetConsumer(false);
    }

    PcmQueueGenerator(const PcmQueueGenerator&) = delete;
    PcmQueueGenerator& operator=(const PcmQueueGenerator&) = delete;

    uint32 Channels() const noexcept override {
        return queue_->Channels();
    }

    uint32 SampleRate() const noexcept override {
        return queue_->SampleRate();
    }

    void Generate(const PlanarView& out) noexcept override {
        queue_->Fill(out, generated_, end_);
        generated_ += out.frameCount;
    }

    uint64 EndFrame() const noexcept override {
        return end_;
    }

    void Reset() noexcept override {
        queue_->ConsumerReset();
        generated_ = 0;
        end_ = NoGeneratorEndFrame;
    }

private:
    SharedPtr<AudioPcmQueue> queue_;
    uint64 generated_ = 0;
    uint64 end_ = NoGeneratorEndFrame;
};

} // namespace

AudioPcmQueue::AudioPcmQueue(UniquePtr<AudioStreamRing> ring, uint32 sampleRate) noexcept
    : ring_(Move(ring)), sampleRate_(sampleRate) {
}

Result<SharedPtr<AudioPcmQueue>> AudioPcmQueue::TryCreate(Allocator& allocator, uint32 channels,
                                                          uint32 sampleRate,
                                                          uint32 capacityFrames) noexcept {
    using Made = Result<SharedPtr<AudioPcmQueue>>;
    if (!IsSupportedClipChannelCount(channels) || sampleRate < MinClipSampleRate ||
        sampleRate > MaxClipSampleRate || capacityFrames < StreamRingMinFrames ||
        capacityFrames > StreamRingMaxFrames) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto ring = AudioStreamRing::TryCreate(allocator, channels, capacityFrames);
    if (!ring) {
        return Made::Failure(ring.Error());
    }

    auto made = SharedPtr<AudioPcmQueue>::TryMake(allocator, Move(ring.Value()), sampleRate);
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<void> AudioPcmQueue::Queue(const PlanarConstView& pcm) noexcept {
    if (pcm.channelCount != ring_->ChannelCount() || ring_->State() != AudioStreamState::Running) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (pcm.frameCount > ring_->WritableFrames()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return ring_->Write(pcm);
}

void AudioPcmQueue::Finish() noexcept {
    ring_->MarkEnded();
}

void AudioPcmQueue::RequestReset() noexcept {
    const uint64 requests = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&resetRequests_);
    platform::AtomicStore<platform::MemoryOrder::Release>(&resetRequests_, requests + 1);
}

uint64 AudioPcmQueue::StarvedFrames() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&starvedFrames_);
}

uint64 AudioPcmQueue::StarvedEpisodes() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&starvedEpisodes_);
}

void AudioPcmQueue::ConsumerReset() noexcept {
    const AudioStreamSnapshot snapshot = ring_->Snapshot();
    if (snapshot.readable != 0) {
        ring_->Consume(snapshot.readable);
    }

    starving_ = false;
}

void AudioPcmQueue::Fill(const PlanarView& out, uint64 generated, uint64& endFrame) noexcept {
    // reset 요청이 있으면 그 전에 넣은 PCM을 버린다(요청 뒤에 넣은 것은 다음 Write다).
    const uint64 requests = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&resetRequests_);
    if (requests != resetsDone_) {
        resetsDone_ = requests;
        ConsumerReset();
    }

    const AudioStreamSnapshot snapshot = ring_->Snapshot();
    const uint32 frames = out.frameCount;
    const uint32 taken = snapshot.readable < frames ? snapshot.readable : frames;
    if (taken != 0) {
        ring_->Peek(taken, out);
        ring_->Consume(taken);
    }

    for (uint32 channel = 0; channel < out.channelCount; ++channel) {
        if (taken < frames) {
            platform::MemoryZero(out.channels[channel] + taken,
                                 static_cast<usize>(frames - taken) * sizeof(float));
        }
    }

    if (taken == frames) {
        starving_ = false;
        return;
    }

    // 끝 상태(Finish 뒤)에서 비었으면 끝이다. 아니면 굶음이다(0을 냈다).
    if (snapshot.state != AudioStreamState::Running) {
        if (endFrame == NoGeneratorEndFrame) {
            endFrame = generated + taken;
        }

        return;
    }

    const uint64 starved = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&starvedFrames_);
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&starvedFrames_,
                                                          starved + (frames - taken));
    if (!starving_) {
        starving_ = true;
        const uint64 episodes =
            platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&starvedEpisodes_);
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&starvedEpisodes_, episodes + 1);
    }
}

Result<UniquePtr<AudioGenerator>> CreatePcmQueueGenerator(SharedPtr<AudioPcmQueue> queue,
                                                          Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<AudioGenerator>>;
    if (!queue) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (queue->HasConsumer()) {
        return Made::Failure(ErrorCode::Busy);
    }

    auto made = UniquePtr<PcmQueueGenerator>::TryMake(allocator, Move(queue));
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(UniquePtr<AudioGenerator>(Move(made.Value())));
}

} // namespace rocks::audio
