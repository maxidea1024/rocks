#include <VoiceChat/VoiceReceiver.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

namespace rocks::voicechat {

namespace {

using platform::MemoryOrder;

constexpr uint64 ReceiverMillisecond = 1'000'000;
// 재생 지연의 상한이다. 창의 앞쪽 절반(32칸)에 들어간다.
constexpr uint32 MaxDelayMilliseconds = 500;
constexpr uint32 SamplesPerMillisecond = VoiceSampleRate / 1000;
// 생성기가 이만큼 불리지 않으면 재생이 멈춘 것이다.
constexpr uint64 StallNanoseconds = 500 * ReceiverMillisecond;
// 마지막 묶음 뒤에도 말하는 것으로 보는 시간(목표 지연에 더함)이다.
constexpr uint32 TalkingHoldMilliseconds = 100;
constexpr uint32 TalkingEndMilliseconds = VoiceFrameMilliseconds;
// 처음 온 묶음보다 이만큼 앞까지 받는다(뒤바뀐 도착).
constexpr uint16 ReorderFrames = 32;
// 번호가 뒤로 갔을 때 새로 시작한 것으로 보는 쉼(1초)이다.
constexpr uint64 RestartSilenceFrames = VoiceSampleRate;
// 이어서 은닉하는 상한(100 ms)이다.
constexpr uint32 MaxConcealRun = 5;
// 모인 소리가 목표보다 이만큼 많으면 바로 줄인다(20 ms 수).
constexpr uint32 ForcedExcessFrames = 200 / VoiceFrameMilliseconds;
// 조용할 때는 최근 2–4초 동안 가장 적게 모였던 양으로 줄인다. 묶음이 몰려 와 잠깐 많아진 것은
// 남는 지연이 아니다. 창이 짧으면 가끔 밀리는 연결에서 줄였다 모자라기를 되풀이한다.
constexpr uint32 SlackWindowFrames = 2000 / VoiceFrameMilliseconds;
constexpr float QuietPeak = 0.01f;
constexpr uint32 FadeSamples = 5 * SamplesPerMillisecond;
// 크기 표시가 20 ms마다 내려가는 비율이다.
constexpr float LevelDecay = 0.8f;

bool AreReceiverSettingsValid(const VoiceReceiverSettings& settings) noexcept {
    return settings.minDelayMilliseconds != 0 &&
           settings.minDelayMilliseconds <= settings.maxDelayMilliseconds &&
           settings.maxDelayMilliseconds <= MaxDelayMilliseconds;
}

int32 FrameDistance(uint16 from, uint16 to) noexcept {
    return static_cast<int16>(static_cast<uint16>(to - from));
}

void Silence(const audio::PlanarView& out, uint32 offset, uint32 frames) noexcept {
    for (uint32 channel = 0; channel < out.channelCount; ++channel) {
        platform::MemorySet(out.channels[channel] + offset, 0,
                            static_cast<usize>(frames) * sizeof(float));
    }
}

void Increment(platform::Atomic<uint64>& counter, uint64 amount = 1) noexcept {
    (void)counter.FetchAdd<MemoryOrder::Relaxed>(amount);
}

} // namespace

class VoiceReceiver::Generator final : public audio::AudioGenerator {
public:
    explicit Generator(SharedPtr<VoiceReceiver> receiver) noexcept : receiver_(Move(receiver)) {
    }

    void SetToken(uint32 token) noexcept {
        token_ = token;
    }

    uint32 Channels() const noexcept override {
        return 1;
    }

    uint32 SampleRate() const noexcept override {
        return VoiceSampleRate;
    }

    void Generate(const audio::PlanarView& out) noexcept override {
        receiver_->Generate(token_, out);
    }

    uint64 EndFrame() const noexcept override {
        return audio::NoGeneratorEndFrame;
    }

    void Reset() noexcept override {
        // 권한을 넘긴 생성기가 새 생성기의 재생을 되돌리지 않게 한다.
        if (receiver_->consumer_.Load<MemoryOrder::Acquire>() == token_) {
            receiver_->restartRequested_.Store<MemoryOrder::Relaxed>(1);
        }
    }

private:
    SharedPtr<VoiceReceiver> receiver_;
    uint32 token_ = 0;
};

Result<SharedPtr<VoiceReceiver>>
VoiceReceiver::TryCreate(Allocator& allocator, UniquePtr<VoiceDecoder> decoder,
                         const VoiceReceiverSettings& settings) noexcept {
    if (!decoder || !AreReceiverSettingsValid(settings)) {
        return Result<SharedPtr<VoiceReceiver>>::Failure(ErrorCode::InvalidArgument);
    }

    return SharedPtr<VoiceReceiver>::TryMake(allocator, ConstructKey{}, Move(decoder), settings);
}

VoiceReceiver::VoiceReceiver(ConstructKey, UniquePtr<VoiceDecoder> decoder,
                             const VoiceReceiverSettings& settings) noexcept
    : settings_(settings), decoder_(Move(decoder)) {
}

// --- 게임 스레드 ---

Result<void> VoiceReceiver::Push(Span<const uint8> bytes, uint64 arrivalNanoseconds) noexcept {
    auto packet = ParseVoicePacket(bytes);
    if (!packet) {
        return Result<void>::Failure(packet.Error());
    }

    Increment(received_);
    const VoicePacketHeader& header = packet.Value().header;
    estimator_.Add(header.frame, arrivalNanoseconds);
    const uint32 lowest =
        math::Min(settings_.minDelayMilliseconds +
                      (playbackBurst_ + SamplesPerMillisecond - 1) / SamplesPerMillisecond,
                  MaxDelayMilliseconds);
    target_.Store<MemoryOrder::Relaxed>(math::Max(
        lowest, math::Min(estimator_.TargetMilliseconds(), settings_.maxDelayMilliseconds)));

    anyArrival_ = true;
    lastArrival_ = arrivalNanoseconds;
    lastOfTalk_ = header.last;
    if (stalled_) {
        Increment(notRendered_);
        return Result<void>::Success();
    }

    const uint32 write = written_.Load<MemoryOrder::Relaxed>();
    if (write - read_.Load<MemoryOrder::Acquire>() == SlotCount) {
        Increment(overflow_);
        return Result<void>::Success();
    }

    Slot& slot = ring_[write & SlotMask];
    slot.size = static_cast<uint16>(bytes.Size());
    platform::MemoryCopy(slot.bytes, bytes.Data(), bytes.Size());
    written_.Store<MemoryOrder::Release>(write + 1);
    return Result<void>::Success();
}

void VoiceReceiver::Update(uint64 nowNanoseconds) noexcept {
    const uint32 renderCalls = renderCalls_.Load<MemoryOrder::Acquire>();
    if (restartStallClock_ || renderCalls != lastRenderCalls_) {
        restartStallClock_ = false;
        lastRenderCalls_ = renderCalls;
        lastRenderChange_ = nowNanoseconds;
        stalled_ = false;
    } else if (!stalled_ && nowNanoseconds > lastRenderChange_ &&
               nowNanoseconds - lastRenderChange_ > StallNanoseconds) {
        // 다시 불리면 지금까지의 말을 내지 않게 한다. 이 뒤에 넣는 묶음은 남는다.
        stalled_ = true;
        flushPosition_.Store<MemoryOrder::Relaxed>(written_.Load<MemoryOrder::Relaxed>());
        (void)flushRequests_.FetchAdd<MemoryOrder::Release>(1);
    }
}

bool VoiceReceiver::IsTalking(uint64 nowNanoseconds) const noexcept {
    if (!anyArrival_) {
        return false;
    }

    const uint64 hold = target_.Load<MemoryOrder::Relaxed>() +
                        (lastOfTalk_ ? TalkingEndMilliseconds : TalkingHoldMilliseconds);
    return nowNanoseconds < lastArrival_ + hold * ReceiverMillisecond;
}

Result<void> VoiceReceiver::SetSettings(const VoiceReceiverSettings& settings) noexcept {
    if (!AreReceiverSettingsValid(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    settings_ = settings;
    return Result<void>::Success();
}

void VoiceReceiver::SetPlaybackBurst(uint32 frames) noexcept {
    playbackBurst_ = math::Min(frames, MaxDelayMilliseconds * SamplesPerMillisecond);
}

void VoiceReceiver::BeginPlayback() noexcept {
    // 앞 생성기의 권한을 거둔다. 이제부터 온 묶음은 새 재생의 것이다.
    (void)consumer_.FetchAdd<MemoryOrder::AcquireRelease>(1);
    restartStallClock_ = true;
    stalled_ = false;
}

Result<UniquePtr<audio::AudioGenerator>>
VoiceReceiver::CreateGenerator(Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<audio::AudioGenerator>>;
    SharedPtr<VoiceReceiver> self = SharedFromThis();
    ROCKS_ASSERT(self);
    auto made = UniquePtr<Generator>::TryMake(allocator, Move(self));
    if (!made) {
        return Made::Failure(made.Error());
    }

    made.Value()->SetToken(consumer_.FetchAdd<MemoryOrder::AcquireRelease>(1) + 1);
    return Made::Success(UniquePtr<audio::AudioGenerator>(Move(made.Value())));
}

float VoiceReceiver::Level() const noexcept {
    return platform::BitCast<float>(levelBits_.Load<MemoryOrder::Relaxed>());
}

VoiceReceiverStats VoiceReceiver::Stats() const noexcept {
    VoiceReceiverStats stats;
    stats.received = received_.Load<MemoryOrder::Relaxed>();
    stats.late = late_.Load<MemoryOrder::Relaxed>();
    stats.duplicate = duplicate_.Load<MemoryOrder::Relaxed>();
    stats.overflow = overflow_.Load<MemoryOrder::Relaxed>();
    stats.notRendered = notRendered_.Load<MemoryOrder::Relaxed>();
    stats.decoded = decoded_.Load<MemoryOrder::Relaxed>();
    stats.recovered = recovered_.Load<MemoryOrder::Relaxed>();
    stats.concealed = concealed_.Load<MemoryOrder::Relaxed>();
    stats.starved = starved_.Load<MemoryOrder::Relaxed>();
    stats.skipped = skipped_.Load<MemoryOrder::Relaxed>();
    stats.restarted = restarted_.Load<MemoryOrder::Relaxed>();
    stats.bufferedMilliseconds = bufferedMilliseconds_.Load<MemoryOrder::Relaxed>();
    stats.targetMilliseconds = target_.Load<MemoryOrder::Relaxed>();
    return stats;
}

// --- AudioRT ---

void VoiceReceiver::Generate(uint32 token, const audio::PlanarView& out) noexcept {
    // 권한을 넘긴 생성기이거나 다른 스레드의 생성기가 읽는 중이면 0을 낸다.
    if (consumer_.Load<MemoryOrder::Acquire>() != token ||
        rendering_.Exchange<MemoryOrder::Acquire>(1) != 0) {
        Silence(out, 0, out.frameCount);
        return;
    }

    const bool restart = restartRequested_.Exchange<MemoryOrder::Relaxed>(0) != 0;
    if (restart || token != activeToken_) {
        activeToken_ = token;
        RestartPlayback();
    }

    const uint32 flushes = flushRequests_.Load<MemoryOrder::Acquire>();
    if (flushes != flushesDone_) {
        flushesDone_ = flushes;
        const uint32 position = flushPosition_.Load<MemoryOrder::Relaxed>();
        if (static_cast<int32>(position - read_.Load<MemoryOrder::Relaxed>()) > 0) {
            read_.Store<MemoryOrder::Release>(position);
        }

        RestartPlayback();
    }

    float* target = out.channels[0];
    uint32 done = 0;
    while (done < out.frameCount) {
        const uint32 left = out.frameCount - done;
        uint32 frames = 0;
        if (blockRead_ < VoiceFrameSamples) {
            frames = math::Min(left, VoiceFrameSamples - blockRead_);
            platform::MemoryCopy(target + done, block_ + blockRead_,
                                 static_cast<usize>(frames) * sizeof(float));
            blockRead_ += frames;
        } else {
            DrainRing();
            if (state_ == State::Idle && FirstInWindow(-1) != nullptr) {
                state_ = State::Buffering;
                bufferingElapsed_ = 0;
                targetFrames_ = TargetFrames();
            }

            if (state_ == State::Buffering && !TryStartTalking()) {
                // 목표 지연이 지나는 순간까지만 기다린다.
                frames = math::Min(left, targetFrames_ * VoiceFrameSamples - bufferingElapsed_);
                bufferingElapsed_ += frames;
                platform::MemorySet(target + done, 0, static_cast<usize>(frames) * sizeof(float));
            } else if (state_ == State::Talking) {
                ProduceBlock();
                blockRead_ = 0;
                continue;
            } else {
                frames = left;
                platform::MemorySet(target + done, 0, static_cast<usize>(frames) * sizeof(float));
                level_ = 0.0f;
            }
        }

        done += frames;
        renderedFrames_ += frames;
    }

    for (uint32 channel = 1; channel < out.channelCount; ++channel) {
        platform::MemoryCopy(out.channels[channel], target,
                             static_cast<usize>(out.frameCount) * sizeof(float));
    }

    levelBits_.Store<MemoryOrder::Relaxed>(platform::BitCast<uint32>(level_));
    bufferedMilliseconds_.Store<MemoryOrder::Relaxed>(
        state_ == State::Talking ? BufferedFrames() * VoiceFrameMilliseconds : 0);
    (void)renderCalls_.FetchAdd<MemoryOrder::Release>(1);
    rendering_.Store<MemoryOrder::Release>(0);
}

void VoiceReceiver::RestartPlayback() noexcept {
    for (WindowSlot& slot : window_) {
        slot.valid = false;
    }

    state_ = State::Idle;
    anyInserted_ = false;
    blockRead_ = VoiceFrameSamples;
    decodedTalk_ = VoiceTalkNumberCount;
    resetDecoder_ = true;
    joinPending_ = false;
    lastSample_ = 0.0f;
    level_ = 0.0f;
}

void VoiceReceiver::DrainRing() noexcept {
    const uint32 written = written_.Load<MemoryOrder::Acquire>();
    // 내는 도중에 권한이 넘어갔으면 그 뒤의 묶음은 새 생성기의 것이다. 권한을 먼저 쓰고 묶음을
    // 넣으므로, 새 묶음이 보이면 새 권한도 보인다.
    if (consumer_.Load<MemoryOrder::Relaxed>() != activeToken_) {
        return;
    }

    for (uint32 read = read_.Load<MemoryOrder::Relaxed>(); read != written; ++read) {
        const Slot& slot = ring_[read & SlotMask];
        // Push가 이미 검사했다.
        if (const auto packet = ParseVoicePacket(Span<const uint8>(slot.bytes, slot.size))) {
            Insert(packet.Value());
        }

        read_.Store<MemoryOrder::Release>(read + 1);
    }
}

void VoiceReceiver::ClearWindow(uint16 firstFrame) noexcept {
    for (WindowSlot& slot : window_) {
        slot.valid = false;
    }

    state_ = State::Idle;
    floor_ = static_cast<uint16>(firstFrame - ReorderFrames);
}

void VoiceReceiver::AdvanceTo(uint16 frame) noexcept {
    // 다른 말의 묶음이 끼어 있어도 남기지 않는다. 칸은 64마다 다시 쓰인다.
    while (floor_ != frame) {
        SlotOf(floor_).valid = false;
        ++floor_;
    }
}

void VoiceReceiver::Insert(const VoicePacketView& packet) noexcept {
    const uint16 frame = packet.header.frame;
    const uint64 silence = renderedFrames_ - lastInsertFrame_;
    if (!anyInserted_) {
        anyInserted_ = true;
        ClearWindow(frame);
    } else {
        const int32 distance = FrameDistance(floor_, frame);
        if (distance >= static_cast<int32>(SlotCount)) {
            // 쉬는 동안에는 floor_가 서 있다. 아직 내지 않은 새 말의 앞부분을 지우지 않는다.
            const WindowSlot* first = state_ != State::Talking ? FirstInWindow(-1) : nullptr;
            const int32 span = first != nullptr ? FrameDistance(first->header.frame, frame) : -1;
            if (span >= 0 && span < static_cast<int32>(SlotCount)) {
                AdvanceTo(first->header.frame);
            } else {
                ClearWindow(frame);
            }
        } else if (distance < 0) {
            if (distance >= -static_cast<int32>(SlotCount) || silence <= RestartSilenceFrames) {
                Increment(late_);
                return;
            }

            Increment(restarted_);
            ClearWindow(frame);
            // 새 인코더의 말 번호가 우연히 같아도 디코더를 비운다.
            decodedTalk_ = VoiceTalkNumberCount;
        }
    }

    lastInsertFrame_ = renderedFrames_;
    WindowSlot& slot = SlotOf(frame);
    if (slot.valid) {
        Increment(duplicate_);
        return;
    }

    slot.valid = true;
    slot.header = packet.header;
    slot.size = static_cast<uint16>(packet.payload.Size());
    platform::MemoryCopy(slot.payload, packet.payload.Data(), packet.payload.Size());
}

const VoiceReceiver::WindowSlot* VoiceReceiver::FirstInWindow(int32 talk) const noexcept {
    for (uint32 offset = 0; offset < SlotCount; ++offset) {
        const WindowSlot& slot = SlotOf(static_cast<uint16>(floor_ + offset));
        if (slot.valid && (talk < 0 || slot.header.talk == talk)) {
            return &slot;
        }
    }

    return nullptr;
}

const VoiceReceiver::WindowSlot* VoiceReceiver::NewestOfTalk() const noexcept {
    for (uint32 offset = SlotCount; offset-- != 0;) {
        const WindowSlot& slot = SlotOf(static_cast<uint16>(floor_ + offset));
        if (slot.valid && slot.header.talk == talk_) {
            return &slot;
        }
    }

    return nullptr;
}

uint32 VoiceReceiver::TargetFrames() const noexcept {
    return math::Max((target_.Load<MemoryOrder::Relaxed>() + VoiceFrameMilliseconds - 1) /
                         VoiceFrameMilliseconds,
                     1u);
}

uint32 VoiceReceiver::BufferedFrames() const noexcept {
    const WindowSlot* newest = NewestOfTalk();
    return newest != nullptr ? static_cast<uint32>(FrameDistance(floor_, newest->header.frame)) + 1
                             : 0;
}

bool VoiceReceiver::TryStartTalking() noexcept {
    // 기다리는 동안 더 앞선 묶음이 올 수 있으므로 매번 다시 고른다.
    const WindowSlot* first = FirstInWindow(-1);
    ROCKS_ASSERT(first != nullptr);
    talk_ = first->header.talk;
    const WindowSlot* newest = NewestOfTalk();
    const uint32 waiting =
        static_cast<uint32>(FrameDistance(first->header.frame, newest->header.frame));
    if (!newest->header.last && waiting < targetFrames_ &&
        bufferingElapsed_ < targetFrames_ * VoiceFrameSamples) {
        return false;
    }

    state_ = State::Talking;
    AdvanceTo(first->header.frame);
    concealRun_ = 0;
    wasQuiet_ = false;
    ResetSlack();
    if (decodedTalk_ != talk_) {
        decodedTalk_ = talk_;
        resetDecoder_ = true;
    }

    return true;
}

void VoiceReceiver::ProduceBlock() noexcept {
    if (resetDecoder_) {
        resetDecoder_ = false;
        decoder_->Reset();
    }

    ReduceDelay();
    WindowSlot& slot = SlotOf(floor_);
    if (slot.valid && slot.header.talk == talk_) {
        PlaySlot(slot);
    } else {
        FillMissing();
    }

    if (joinPending_) {
        joinPending_ = false;
        SmoothJoin();
    }

    if (state_ == State::Idle) {
        // 말이 끝났다. 다음은 0이므로 끝을 줄인다.
        for (uint32 index = 0; index < FadeSamples; ++index) {
            block_[VoiceFrameSamples - 1 - index] *=
                static_cast<float>(index) / static_cast<float>(FadeSamples);
        }
    }

    float peak = 0.0f;
    for (const float sample : block_) {
        peak = math::Max(peak, math::Abs(sample));
    }

    lastSample_ = block_[VoiceFrameSamples - 1];
    wasQuiet_ = peak < QuietPeak;
    level_ = math::Max(peak, level_ * LevelDecay);
}

void VoiceReceiver::ReduceDelay() noexcept {
    // 말하는 동안에도 목표가 바뀐다. 첫 말은 편차를 모르고 넉넉히 모은 채 시작한다.
    const uint32 target = TargetFrames();
    const uint32 buffered = BufferedFrames();
    if (buffered > target + ForcedExcessFrames) {
        SkipFrames(buffered - target);
        return;
    }

    lowestBuffered_ = math::Min(lowestBuffered_, buffered);
    const uint32 lowest = math::Min(previousLowestBuffered_, lowestBuffered_);
    if (++slackFrames_ == SlackWindowFrames) {
        previousLowestBuffered_ = lowestBuffered_;
        lowestBuffered_ = buffered;
        slackFrames_ = 0;
    }

    if (wasQuiet_ && lowest > target) {
        SkipFrames(1);
        // 버린 만큼 적게 모인 것으로 고쳐, 이어지는 조용한 20 ms에서 또 줄일지 바로 판단한다.
        --previousLowestBuffered_;
        --lowestBuffered_;
    }
}

void VoiceReceiver::ResetSlack() noexcept {
    // 창 하나를 다 볼 때까지는 남는 것이 없다고 본다.
    previousLowestBuffered_ = 0;
    lowestBuffered_ = SlotCount;
    slackFrames_ = 0;
}

void VoiceReceiver::SkipFrames(uint32 frames) noexcept {
    for (uint32 index = 0; index < frames; ++index) {
        WindowSlot& slot = SlotOf(floor_);
        // 마지막 하나는 풀어서 버려 디코더의 상태를 잇는다.
        if (index + 1 == frames && slot.valid && slot.header.talk == talk_) {
            (void)decoder_->Decode(slot.Payload(), Span<float>(block_));
        }

        AdvanceTo(static_cast<uint16>(floor_ + 1));
    }

    Increment(skipped_, frames);
    concealRun_ = 0;
    joinPending_ = true;
}

void VoiceReceiver::PlaySlot(WindowSlot& slot) noexcept {
    Count(decoder_->Decode(slot.Payload(), Span<float>(block_)));
    concealRun_ = 0;
    AdvanceTo(static_cast<uint16>(floor_ + 1));
    if (slot.header.last) {
        state_ = State::Idle;
    }
}

void VoiceReceiver::FillMissing() noexcept {
    const WindowSlot* later = FirstInWindow(talk_);
    if (later != nullptr) {
        const uint32 missing = static_cast<uint32>(FrameDistance(floor_, later->header.frame));
        if (concealRun_ >= MaxConcealRun) {
            // 너무 길게 잃었다. 남은 묶음으로 건너뛴다.
            Increment(skipped_, missing);
            AdvanceTo(later->header.frame);
            joinPending_ = true;
            PlaySlot(SlotOf(floor_));
            return;
        }

        if (missing == 1) {
            Count(decoder_->DecodeForwardError(later->Payload(), Span<float>(block_)));
        } else {
            decoder_->Conceal(Span<float>(block_));
            Count(VoiceDecodeResult::Concealed);
        }

        ++concealRun_;
        AdvanceTo(static_cast<uint16>(floor_ + 1));
        return;
    }

    decoder_->Conceal(Span<float>(block_));
    const WindowSlot* other = FirstInWindow(-1);
    if (other != nullptr) {
        // 마지막 묶음을 잃었다. 다음 말이 이미 왔으므로 이 말은 끝났고, 더 오는 것은 늦은 묶음이다.
        Count(VoiceDecodeResult::Concealed);
        AdvanceTo(other->header.frame);
        state_ = State::Idle;
        return;
    }

    // 아직 오지 않았다. 번호를 올리지 않아 늦게 온 말도 낸다.
    Increment(starved_);
    if (++concealRun_ >= MaxConcealRun) {
        state_ = State::Idle;
    }
}

void VoiceReceiver::SmoothJoin() noexcept {
    const float difference = lastSample_ - block_[0];
    for (uint32 index = 0; index < FadeSamples; ++index) {
        const float weight = 1.0f - static_cast<float>(index) / static_cast<float>(FadeSamples);
        block_[index] = math::Clamp(block_[index] + difference * weight, -1.0f, 1.0f);
    }
}

void VoiceReceiver::Count(VoiceDecodeResult result) noexcept {
    switch (result) {
    case VoiceDecodeResult::Decoded:
        Increment(decoded_);
        break;
    case VoiceDecodeResult::Recovered:
        Increment(recovered_);
        break;
    case VoiceDecodeResult::Concealed:
        Increment(concealed_);
        break;
    }
}

} // namespace rocks::voicechat
