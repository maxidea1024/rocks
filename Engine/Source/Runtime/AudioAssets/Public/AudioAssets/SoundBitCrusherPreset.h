#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 bit crusher 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE
// USourceEffectBitCrusherPreset).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundBitCrusherPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundBitCrusherPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Bit Crusher", DisplayName = "Sample Rate (Hz)", Min = 0.1,
                   Max = 96000, SliderMax = 16000)
    float sampleRate = 8000.0f;
    ROCKS_PROPERTY(Edit, Category = "Bit Crusher", Min = 1, Max = 24, SliderMax = 16)
    float bitDepth = 8.0f;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
