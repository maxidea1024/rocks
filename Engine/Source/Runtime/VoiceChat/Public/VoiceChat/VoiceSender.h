#pragma once

#include <Audio/EnvelopeDetector.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <VoiceChat/VoiceCodec.h>
#include <VoiceChat/VoicePacket.h>

namespace rocks::audio {
class AudioCaptureReader;
}

// 마이크 소리를 음성 묶음으로 만든다(Docs/Design/AudioSystem 3.69.4절). 말이 있을 때만 20 ms마다
// 묶음 하나를 내고, 말의 마지막 묶음에는 표지를 단다.
//
// 사용 예(게임 스레드, 묶음마다):
//   auto sender = VoiceSender::TryCreate(allocator, Move(encoder), settings);
//   sender.Value()->SetTalking(keyIsDown);              // PushToTalk
//   sender.Value()->Update(*reader, packetSink);        // 만든 묶음마다 OnVoicePacket
//   ...
//   sender.Value()->EndTalk(packetSink);                // 마이크를 닫기 전에
//
// 마이크는 48 kHz mono로 열고 링을 길게(1,000 ms) 잡는다. 기본 200 ms에서는 게임 스레드가 멈춘 동안
// 새 소리가 버려진다. 한 스레드만 부른다. 만든 뒤에는 할당하지 않는다.
namespace rocks::voicechat {

// 말을 언제 보내는지다.
enum class VoiceActivation : uint8 {
    // SetTalking(true)인 동안 보낸다.
    PushToTalk,
    // 소리 크기가 문턱을 넘는 동안 보낸다.
    OpenMic
};

struct VoiceSenderSettings {
    VoiceActivation activation = VoiceActivation::PushToTalk;
    // OpenMic의 문턱(peak 진폭 0–1)과 크기를 따라가는 시간이다.
    float activationThreshold = 0.08f;
    float activationAttackMilliseconds = 2.0f;
    float activationReleaseMilliseconds = 1100.0f;
    // OpenMic의 잡음 게이트다. 말하는 중에 이보다 조용해지면 소리를 줄인다.
    float gateThreshold = 0.08f;
    float gateAttackMilliseconds = 50.0f;
    float gateReleaseMilliseconds = 300.0f;
    // 보내는 소리에 곱한다. 크기 판정에는 쓰지 않는다.
    float inputGain = 1.0f;
};

// 만든 묶음을 받는다. 호출 중에만 bytes가 유효하다.
class VoicePacketSink {
public:
    virtual void OnVoicePacket(Span<const uint8> bytes) noexcept = 0;

protected:
    ~VoicePacketSink() = default;
};

// 누계다.
struct VoiceSenderStats {
    uint64 packets = 0;
    uint64 talks = 0;
    // 게임 스레드가 밀려 버린 마이크 frame이다.
    uint64 droppedFrames = 0;
    uint64 encodeErrors = 0;
};

class ROCKS_VOICECHAT_API VoiceSender {
public:
    // 오류: encoder null이나 settings 범위 밖(유한한 0 이상이 아님) InvalidArgument, 할당 실패.
    // firstFrame·firstTalk은 번호가 시작하는 값이다 — 연결마다 다르게 준다.
    [[nodiscard]] static Result<UniquePtr<VoiceSender>>
    TryCreate(Allocator& allocator, UniquePtr<VoiceEncoder> encoder,
              const VoiceSenderSettings& settings, uint16 firstFrame = 0,
              uint8 firstTalk = 0) noexcept;

    VoiceSender(UniquePtr<VoiceEncoder> encoder, const VoiceSenderSettings& settings,
                uint16 firstFrame, uint8 firstTalk) noexcept;

    VoiceSender(const VoiceSender&) = delete;
    VoiceSender& operator=(const VoiceSender&) = delete;

    // 다음 20 ms부터 적용한다. 말하는 방식이 바뀌면 지금 말은 다음 Update에서 끝난다. 범위 밖이면
    // InvalidArgument이고 앞의 값을 지킨다.
    Result<void> SetSettings(const VoiceSenderSettings& settings) noexcept;
    // VoiceEncoder::SetBitrate와 같다.
    Result<void> SetBitrate(uint32 bitsPerSecond) noexcept;

    // PushToTalk의 단추다. 누르면 다음 Update가 그 전의 소리를 버리고, 놓으면 그때까지의 소리를
    // 보내고 말을 끝낸다. OpenMic에서는 아무 일도 하지 않는다.
    void SetTalking(bool talking) noexcept;
    // 음소거하면 다음 Update에서 말이 끝나고 그동안의 소리는 버린다.
    void SetMuted(bool muted) noexcept;

    bool IsMuted() const noexcept {
        return muted_;
    }

    // 지금 말하는 중인가다.
    bool IsTalking() const noexcept {
        return inTalk_;
    }

    // 배율을 곱하기 전 마이크 소리의 크기(peak 진폭)다. 음소거해도 움직인다.
    float Level() const noexcept {
        return envelope_.envelope;
    }

    const VoiceSenderStats& Stats() const noexcept {
        return stats_;
    }

    // reader(48 kHz)에 모인 소리를 묶음으로 만든다. 200 ms보다 많이 밀렸으면 말을 끝내고 모두
    // 버린다. rate가 다르면 InvalidArgument다.
    Result<void> Update(audio::AudioCaptureReader& reader, VoicePacketSink& sink) noexcept;
    // 말하는 중이면 0인 마지막 묶음을 보내 끝내고, 모은 소리와 크기를 잊는다. 마이크를 닫거나 앱이
    // 뒤로 가기 전에 부른다.
    void EndTalk(VoicePacketSink& sink) noexcept;

private:
    void FinishTalk(VoicePacketSink& sink) noexcept;
    void ProcessFrame(VoicePacketSink& sink) noexcept;
    void StartTalk(VoicePacketSink& sink) noexcept;
    void FinishReleased(audio::AudioCaptureReader& reader, uint32 remaining,
                        VoicePacketSink& sink) noexcept;
    void DiscardAll(audio::AudioCaptureReader& reader) noexcept;
    // frame_의 20 ms를 보낸다.
    void Send(const float* pcm, uint16 frame, bool last, VoicePacketSink& sink) noexcept;
    void Advance(uint32 frames) noexcept;
    void ApplySettings(const VoiceSenderSettings& settings) noexcept;
    bool ReadFrames(audio::AudioCaptureReader& reader, uint32 frames) noexcept;

    UniquePtr<VoiceEncoder> encoder_;
    VoiceSenderSettings settings_;
    audio::EnvelopeDetector detector_;
    audio::EnvelopeState envelope_;
    VoiceSenderStats stats_;
    float gateAttackStep_ = 1.0f;
    float gateReleaseStep_ = 1.0f;
    float gate_ = 1.0f;
    // 이번 20 ms와, 아직 보내지 않은 바로 앞 20 ms다.
    float current_[VoiceFrameSamples] = {};
    float previous_[VoiceFrameSamples] = {};
    bool previousValid_ = false;
    uint16 frame_ = 0;
    uint8 talk_ = 0;
    // 다음 칸까지 모인 frame이다. 0으로 채워 보낸 만큼 음수가 된다.
    int32 pendingFrames_ = 0;
    bool talking_ = false;
    bool muted_ = false;
    bool inTalk_ = false;
    bool finishing_ = false;
    bool discardBeforeTalk_ = false;
};

} // namespace rocks::voicechat
