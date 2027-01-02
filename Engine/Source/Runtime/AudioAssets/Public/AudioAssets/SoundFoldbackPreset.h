#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 foldback 왜곡 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE
// USourceEffectFoldbackDistortionPreset). threshold를 넘은 파형을 안쪽으로 되접는다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundFoldbackPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundFoldbackPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Distortion", DisplayName = "Input Gain (dB)", Min = 0,
                   Max = 60, SliderMax = 20)
    float inputGainDb = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Distortion", DisplayName = "Threshold (dB)", Min = -90,
                   Max = 0)
    float thresholdDb = -6.0f;
    ROCKS_PROPERTY(Edit, Category = "Distortion", DisplayName = "Output Gain (dB)", Min = -90,
                   Max = 20)
    float outputGainDb = -3.0f;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
