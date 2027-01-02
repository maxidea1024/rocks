#pragma once

#include <Audio/AudioEffect.h>

// 왼쪽과 오른쪽을 2×2 행렬로 섞는 효과다(Docs/Design/AudioSystem 3.72.4절 — UE
// FSourceEffectMidSideSpreader, FSourceEffectPanner). kind 둘이 함께 쓴다. stereo가 아니면 그대로
// 지나간다(UE).
namespace rocks::audio {

class StereoMatrixEffect final : public AudioEffect {
public:
    // params.kind는 MidSideSpreader나 Panner다.
    StereoMatrixEffect(uint32 sampleRate, uint32 channels,
                       const AudioEffectParams& params) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return kind_;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override;

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override;

    void Reset() noexcept override;

    uint32 Channels() const noexcept override {
        return channels_;
    }

    uint32 MaxFrames() const noexcept override {
        return MaxBlockFrames;
    }

private:
    // {왼쪽 ← 왼쪽, 왼쪽 ← 오른쪽, 오른쪽 ← 왼쪽, 오른쪽 ← 오른쪽}이다.
    static constexpr uint32 GainCount = 4;

    struct Matrix {
        float gains[GainCount] = {1.0f, 0.0f, 0.0f, 1.0f};
    };

    static Matrix MakeMatrix(const AudioEffectParams& params) noexcept;

    AudioEffectKind kind_ = AudioEffectKind::Panner;
    Matrix current_;
    Matrix target_;
    Matrix step_;
    // 값을 옮기는 길이와 남은 길이(frame)다.
    uint32 rampFrames_ = 0;
    uint32 remaining_ = 0;
    uint32 channels_ = 0;
};

} // namespace rocks::audio
