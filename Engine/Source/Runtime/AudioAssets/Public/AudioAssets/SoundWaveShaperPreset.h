#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 wave shaper 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE
// USourceEffectWaveShaperPreset).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundWaveShaperPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundWaveShaperPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    // 1보다 작은 값은 1과 같다(UE).
    ROCKS_PROPERTY(Edit, Category = "Wave Shaper", Min = 0, SliderMax = 500) float amount = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Wave Shaper", DisplayName = "Output Gain (dB)", Min = -60,
                   Max = 20)
    float outputGainDb = 0.0f;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
