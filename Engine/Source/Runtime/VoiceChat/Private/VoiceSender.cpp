#include <VoiceChat/VoiceSender.h>

#include <Audio/AudioBuffer.h>
#include <Audio/AudioCaptureStream.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

namespace rocks::voicechat {

namespace {

// 이보다 많이 밀리면 지난 소리를 보내지 않고 버린다(200 ms).
constexpr uint32 MaxBacklogFrames = 10 * VoiceFrameSamples;

bool IsSettingValid(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool AreSenderSettingsValid(const VoiceSenderSettings& settings) noexcept {
    return IsSettingValid(settings.activationThreshold) &&
           IsSettingValid(settings.activationAttackMilliseconds) &&
           IsSettingValid(settings.activationReleaseMilliseconds) &&
           IsSettingValid(settings.gateThreshold) &&
           IsSettingValid(settings.gateAttackMilliseconds) &&
           IsSettingValid(settings.gateReleaseMilliseconds) && IsSettingValid(settings.inputGain);
}

// 0에서 1까지 milliseconds에 걸쳐 가는 표본마다의 차이다(0이면 바로).
float RampStep(float milliseconds) noexcept {
    const float samples = milliseconds * 0.001f * static_cast<float>(VoiceSampleRate);
    return samples > 1.0f ? 1.0f / samples : 1.0f;
}

} // namespace

Result<UniquePtr<VoiceSender>> VoiceSender::TryCreate(Allocator& allocator,
                                                      UniquePtr<VoiceEncoder> encoder,
                                                      const VoiceSenderSettings& settings,
                                                      uint16 firstFrame, uint8 firstTalk) noexcept {
    if (!encoder || !AreSenderSettingsValid(settings)) {
        return Result<UniquePtr<VoiceSender>>::Failure(ErrorCode::InvalidArgument);
    }

    return UniquePtr<VoiceSender>::TryMake(allocator, Move(encoder), settings, firstFrame,
                                           firstTalk);
}

VoiceSender::VoiceSender(UniquePtr<VoiceEncoder> encoder, const VoiceSenderSettings& settings,
                         uint16 firstFrame, uint8 firstTalk) noexcept
    : encoder_(Move(encoder)), frame_(firstFrame),
      talk_(static_cast<uint8>(firstTalk % VoiceTalkNumberCount)) {
    ApplySettings(settings);
}

void VoiceSender::ApplySettings(const VoiceSenderSettings& settings) noexcept {
    settings_ = settings;
    detector_ = audio::MakeEnvelopeDetector(VoiceSampleRate, settings.activationAttackMilliseconds,
                                            settings.activationReleaseMilliseconds,
                                            audio::EnvelopePeakMode::Peak, false);
    gateAttackStep_ = RampStep(settings.gateAttackMilliseconds);
    gateReleaseStep_ = RampStep(settings.gateReleaseMilliseconds);
}

Result<void> VoiceSender::SetSettings(const VoiceSenderSettings& settings) noexcept {
    if (!AreSenderSettingsValid(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (settings.activation != settings_.activation) {
        finishing_ = inTalk_;
        previousValid_ = false;
    }

    ApplySettings(settings);
    return Result<void>::Success();
}

Result<void> VoiceSender::SetBitrate(uint32 bitsPerSecond) noexcept {
    return encoder_->SetBitrate(bitsPerSecond);
}

void VoiceSender::SetTalking(bool talking) noexcept {
    if (talking_ == talking) {
        return;
    }

    talking_ = talking;
    if (settings_.activation != VoiceActivation::PushToTalk) {
        return;
    }

    if (talking) {
        // 앞의 말이 아직 끝나지 않았으면 그 소리는 앞의 말에 들어간다.
        discardBeforeTalk_ = !inTalk_ && !finishing_;
    } else {
        // 누른 뒤의 소리가 20 ms에 못 미쳐 아직 말이 시작되지 않았어도 보낸다.
        finishing_ = inTalk_ || !discardBeforeTalk_;
    }
}

void VoiceSender::SetMuted(bool muted) noexcept {
    // 음소거하는 동안 링에 남은 소리도 버린다.
    discardBeforeTalk_ = discardBeforeTalk_ || (muted_ && !muted);
    muted_ = muted;
}

Result<void> VoiceSender::Update(audio::AudioCaptureReader& reader,
                                 VoicePacketSink& sink) noexcept {
    if (reader.SampleRate() != VoiceSampleRate) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (muted_) {
        FinishTalk(sink);
        previousValid_ = false;
    }

    uint32 available = reader.AvailableFrames();
    if (available > MaxBacklogFrames) {
        FinishTalk(sink);
        discardBeforeTalk_ = false;
        stats_.droppedFrames += available;
        DiscardAll(reader);
        return Result<void>::Success();
    }

    if (discardBeforeTalk_) {
        discardBeforeTalk_ = false;
        if (inTalk_) {
            FinishTalk(sink);
        }

        DiscardAll(reader);
        return Result<void>::Success();
    }

    while (available >= VoiceFrameSamples && ReadFrames(reader, VoiceFrameSamples)) {
        available -= VoiceFrameSamples;
        ProcessFrame(sink);
    }

    if (finishing_) {
        FinishReleased(reader, available, sink);
    }

    return Result<void>::Success();
}

void VoiceSender::EndTalk(VoicePacketSink& sink) noexcept {
    FinishTalk(sink);
    // 다음에 읽는 소리는 이어진 소리가 아니다.
    previousValid_ = false;
    envelope_ = {};
}

void VoiceSender::FinishTalk(VoicePacketSink& sink) noexcept {
    finishing_ = false;
    if (!inTalk_) {
        return;
    }

    platform::MemorySet(current_, 0, sizeof(current_));
    Send(current_, frame_, true, sink);
    // 읽지 않은 20 ms를 보냈으므로 다음에 읽는 만큼은 칸 번호를 올리지 않는다.
    ++frame_;
    pendingFrames_ -= static_cast<int32>(VoiceFrameSamples);
}

void VoiceSender::FinishReleased(audio::AudioCaptureReader& reader, uint32 remaining,
                                 VoicePacketSink& sink) noexcept {
    if (remaining == 0 || remaining >= VoiceFrameSamples || !ReadFrames(reader, remaining)) {
        FinishTalk(sink);
        return;
    }

    if (!inTalk_) {
        StartTalk(sink);
    }

    platform::MemorySet(current_ + remaining, 0,
                        static_cast<usize>(VoiceFrameSamples - remaining) * sizeof(float));
    for (uint32 index = 0; index < remaining; ++index) {
        (void)audio::NextEnvelope(detector_, envelope_, current_[index]);
        current_[index] *= settings_.inputGain;
    }

    Send(current_, frame_, true, sink);
    ++frame_;
    pendingFrames_ -= static_cast<int32>(VoiceFrameSamples - remaining);
}

void VoiceSender::DiscardAll(audio::AudioCaptureReader& reader) noexcept {
    previousValid_ = false;
    for (uint32 left = reader.AvailableFrames(); left != 0;) {
        const uint32 frames = math::Min(left, VoiceFrameSamples);
        if (!ReadFrames(reader, frames)) {
            return;
        }

        left -= frames;
        Advance(frames);
    }
}

bool VoiceSender::ReadFrames(audio::AudioCaptureReader& reader, uint32 frames) noexcept {
    audio::PlanarView view;
    view.channels[0] = current_;
    view.channelCount = 1;
    view.frameCount = frames;
    return reader.Read(view) == frames;
}

void VoiceSender::ProcessFrame(VoicePacketSink& sink) noexcept {
    const bool openMic = settings_.activation == VoiceActivation::OpenMic;
    // 크기는 배율을 곱하기 전에 잰다. 게이트 이득은 표본마다 움직인다.
    float loudest = 0.0f;
    float gate = inTalk_ ? gate_ : 1.0f;
    for (float& sample : current_) {
        const float envelope = audio::NextEnvelope(detector_, envelope_, sample);
        loudest = math::Max(loudest, envelope);
        float gain = settings_.inputGain;
        if (openMic) {
            gate = envelope > settings_.gateThreshold ? math::Min(gate + gateAttackStep_, 1.0f)
                                                      : math::Max(gate - gateReleaseStep_, 0.0f);
            gain *= gate;
        }

        sample *= gain;
    }

    gate_ = gate;
    bool keepPrevious = false;
    const bool active = openMic ? loudest > settings_.activationThreshold : talking_ || finishing_;
    if (!muted_ && (inTalk_ || active)) {
        if (!inTalk_) {
            StartTalk(sink);
        }

        // 놓은 단추의 말은 FinishReleased가 끝낸다.
        Send(current_, frame_, openMic && !active && !finishing_, sink);
    } else if (!muted_ && openMic) {
        platform::MemoryCopy(previous_, current_, sizeof(previous_));
        keepPrevious = true;
    }

    const uint16 before = frame_;
    Advance(VoiceFrameSamples);
    // 0으로 채워 끝낸 말의 몫이면 번호가 오르지 않는다. 그 번호는 이미 썼다.
    previousValid_ = keepPrevious && frame_ != before;
}

void VoiceSender::StartTalk(VoicePacketSink& sink) noexcept {
    talk_ = static_cast<uint8>((talk_ + 1) % VoiceTalkNumberCount);
    inTalk_ = true;
    ++stats_.talks;
    encoder_->Reset();
    // 앞의 말을 0으로 채워 끝낸 몫이 남아 있으면 잊는다. 같은 칸 번호를 두 번 쓰지 않는다.
    pendingFrames_ = math::Max(pendingFrames_, 0);
    if (previousValid_) {
        previousValid_ = false;
        Send(previous_, static_cast<uint16>(frame_ - 1), false, sink);
    }
}

void VoiceSender::Send(const float* pcm, uint16 frame, bool last, VoicePacketSink& sink) noexcept {
    uint8 bytes[MaxVoicePacketBytes];
    const Span<uint8> packet(bytes);
    if (last) {
        inTalk_ = false;
        finishing_ = false;
    }

    auto encoded = encoder_->Encode(Span<const float>(pcm, VoiceFrameSamples),
                                    packet.RightChop(VoicePacketHeaderBytes));
    if (!encoded || encoded.Value() == 0 || encoded.Value() > MaxVoicePayloadBytes) {
        ++stats_.encodeErrors;
        return;
    }

    VoicePacketHeader header;
    header.frame = frame;
    header.talk = talk_;
    header.last = last;
    WriteVoicePacketHeader(header, packet);
    ++stats_.packets;
    sink.OnVoicePacket(packet.Left(VoicePacketHeaderBytes + encoded.Value()));
}

void VoiceSender::Advance(uint32 frames) noexcept {
    pendingFrames_ += static_cast<int32>(frames);
    while (pendingFrames_ >= static_cast<int32>(VoiceFrameSamples)) {
        pendingFrames_ -= static_cast<int32>(VoiceFrameSamples);
        ++frame_;
    }
}

} // namespace rocks::voicechat
