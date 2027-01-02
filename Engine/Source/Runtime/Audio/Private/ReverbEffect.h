#pragma once

#include <Audio/PlateReverb.h>
#include <Core/Memory/Allocator.h>

// 리버브 효과다(Docs/Design/AudioSystem 3.47.5절 — UE FSubmixEffectReverb). wet level을 입력에 블록
// ramp로 걸어 plate 리버브에 넣고, 출력을 버스 채널(mono·stereo·quad)로 낸다. dry level은 체인이
// 더한다(DryLevel).
namespace rocks::audio {

class ReverbEffect final : public AudioEffect {
public:
    // memory는 PlateReverb::FloatsFor(sampleRate) + 4 × maxFrames float다(소유를 넘겨받아
    // allocator로 돌려준다).
    ReverbEffect(Allocator& allocator, float* memory, uint32 sampleRate, uint32 channels,
                 uint32 maxFrames, const ReverbEffectParams& params) noexcept;
    ~ReverbEffect() override;

    ReverbEffect(const ReverbEffect&) = delete;
    ReverbEffect& operator=(const ReverbEffect&) = delete;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Reverb;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override;

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override;

    float DryLevel() const noexcept override {
        return dryLevel_;
    }

    // UE GetDesiredInputChannelCountOverride(리버브 2)다.
    uint32 InputChannelOverride() const noexcept override {
        return ReverbInputChannels;
    }

    void Reset() noexcept override;

    uint32 Channels() const noexcept override {
        return channels_;
    }

    // scratch 크기(생성 때 maxFrames)다.
    uint32 MaxFrames() const noexcept override {
        return maxFrames_;
    }

    // 첫 반사가 나오기까지의 시간에 지연선 사이의 틈을 더한 것이다.
    uint32 TailHoldFrames() const noexcept override {
        return tailHoldFrames_;
    }

    // 효과 하나가 쓰는 float 수다(지연선 + scratch 넷).
    static usize FloatsFor(uint32 sampleRate, uint32 maxFrames) noexcept;

    static constexpr uint32 ReverbInputChannels = 2;

private:
    void Apply(const ReverbEffectParams& params) noexcept;

    Allocator& allocator_;
    float* memory_ = nullptr;
    PlateReverb plate_;
    uint32 channels_ = 0;
    uint32 maxFrames_ = 0;
    uint32 sampleRate_ = 0;
    uint32 tailHoldFrames_ = 0;
    float* scaledLeft_ = nullptr;
    float* scaledRight_ = nullptr;
    float* reverbLeft_ = nullptr;
    float* reverbRight_ = nullptr;
    float wetLevel_ = 0.0f;
    // 지난 블록의 wet이다(음수 = 아직 없음 — 첫 블록은 지금 값, UE CurrentWetDry −1).
    float lastWet_ = -1.0f;
    float dryLevel_ = 0.0f;
    ReverbQuadBehavior quad_ = ReverbQuadBehavior::QuadMatched;
};

} // namespace rocks::audio
