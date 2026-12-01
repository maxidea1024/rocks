#pragma once

#include <AudioAssets/BusEffectPreset.h>

// 버스 리버브 프리셋이다(Docs/Design/AudioSystem 3.47.5·3.47.6절, UE USubmixEffectReverbPreset —
// FSubmixEffectReverbSettings 필드·기본값, gain은 UE 새 에셋 값 1).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API BusReverbPreset final : public BusEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit BusReverbPreset(Allocator& allocator) noexcept : BusEffectPreset(allocator) {
    }

    ROCKS_PROPERTY() bool bypassEarlyReflections = false;
    ROCKS_PROPERTY() float reflectionsDelay = 0.007f;
    ROCKS_PROPERTY() float gainHf = 0.89f;
    ROCKS_PROPERTY() float reflectionsGain = 0.05f;
    ROCKS_PROPERTY() bool bypassLateReflections = false;
    ROCKS_PROPERTY() float lateDelay = 0.1f;
    ROCKS_PROPERTY() float decayTime = 1.49f;
    ROCKS_PROPERTY() float density = 0.85f;
    ROCKS_PROPERTY() float diffusion = 0.85f;
    ROCKS_PROPERTY() float airAbsorptionGainHf = 0.994f;
    ROCKS_PROPERTY() float decayHfRatio = 0.83f;
    ROCKS_PROPERTY() float lateGain = 1.26f;
    ROCKS_PROPERTY() float gain = 1.0f;
    ROCKS_PROPERTY() float wetLevel = 0.3f;
    ROCKS_PROPERTY() float dryLevel = 0.0f;
    ROCKS_PROPERTY() bool bypass = false;

    Result<void> MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
