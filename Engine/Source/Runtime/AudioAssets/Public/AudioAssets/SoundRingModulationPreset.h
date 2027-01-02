#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 ring modulation 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE
// USourceEffectRingModulationPreset).
namespace rocks {

// 곱하는 파형이다(UE ERingModulatorTypeSourceEffect — 순서 그대로).
ROCKS_ENUM()
enum class SoundRingModulatorShape : uint8 {
    Sine,
    Saw,
    Triangle,
    Square
};

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundRingModulationPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundRingModulationPreset(Allocator& allocator) noexcept
        : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Ring Modulation", DisplayName = "Modulator Type")
    SoundRingModulatorShape shape = SoundRingModulatorShape::Sine;
    // 10 Hz보다 낮거나 10000 Hz보다 높으면 그 값으로 낸다(UE).
    ROCKS_PROPERTY(Edit, Category = "Ring Modulation", DisplayName = "Frequency (Hz)", Min = 5,
                   SliderMax = 5000)
    float frequency = 100.0f;
    ROCKS_PROPERTY(Edit, Category = "Ring Modulation", Min = 0, Max = 1) float depth = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Ring Modulation", Min = 0, Max = 1) float dryLevel = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Ring Modulation", Min = 0, Max = 1) float wetLevel = 1.0f;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
