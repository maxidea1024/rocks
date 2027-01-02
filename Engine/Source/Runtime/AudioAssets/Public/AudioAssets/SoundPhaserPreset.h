#pragma once

#include <AudioAssets/Modulation/ControlLfo.h>
#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 phaser 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE USourceEffectPhaserPreset).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundPhaserPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundPhaserPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Phaser", Min = 0, Max = 1) float wetLevel = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Phaser", DisplayName = "Frequency (Hz)", Min = 0,
                   SliderMax = 5)
    float frequency = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Phaser", Min = 0, Max = 1) float feedback = 0.3f;
    ROCKS_PROPERTY(Edit, Category = "Phaser", DisplayName = "LFO Type")
    LfoShape lfoShape = LfoShape::Sine;
    // 켜면 오른쪽 채널의 LFO를 90도 앞선다.
    ROCKS_PROPERTY(Edit, Category = "Phaser") bool useQuadraturePhase = false;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
