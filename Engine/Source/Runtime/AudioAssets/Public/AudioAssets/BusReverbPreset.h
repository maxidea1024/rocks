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

    ROCKS_PROPERTY(Edit, Category = "Early Reflections") bool bypassEarlyReflections = false;
    ROCKS_PROPERTY(Edit, Category = "Early Reflections", Min = 0, Max = 0.3, Units = "Seconds",
                   EnableIf = "!bypass && !bypassEarlyReflections")
    float reflectionsDelay = 0.007f;
    ROCKS_PROPERTY(Edit, Category = "Early Reflections", DisplayName = "High Frequency Gain",
                   Min = 0, Max = 1, EnableIf = "!bypass && !bypassEarlyReflections")
    float gainHf = 0.89f;
    ROCKS_PROPERTY(Edit, Category = "Early Reflections", Min = 0, Max = 3.16,
                   EnableIf = "!bypass && !bypassEarlyReflections")
    float reflectionsGain = 0.05f;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections") bool bypassLateReflections = false;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections", Min = 0, Max = 0.1, Units = "Seconds",
                   EnableIf = "!bypass && !bypassLateReflections")
    float lateDelay = 0.1f;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections", Min = 0.1, Max = 20, Units = "Seconds",
                   EnableIf = "!bypass && !bypassLateReflections")
    float decayTime = 1.49f;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections", Min = 0, Max = 1,
                   EnableIf = "!bypass && !bypassLateReflections")
    float density = 0.85f;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections", Min = 0, Max = 1,
                   EnableIf = "!bypass && !bypassLateReflections")
    float diffusion = 0.85f;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections",
                   DisplayName = "High Frequency Air Absorption Gain", Min = 0, Max = 1,
                   EnableIf = "!bypass && !bypassLateReflections")
    float airAbsorptionGainHf = 0.994f;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections", DisplayName = "High Frequency Decay Ratio",
                   Min = 0.1, Max = 2, EnableIf = "!bypass && !bypassLateReflections")
    float decayHfRatio = 0.83f;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections", DisplayName = "Late Reflections Gain",
                   Min = 0, Max = 10, EnableIf = "!bypass && !bypassLateReflections")
    float lateGain = 1.26f;
    ROCKS_PROPERTY(Edit, Category = "Late Reflections", Min = 0, Max = 1,
                   EnableIf = "!bypass && !bypassLateReflections")
    float gain = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Routing", Min = 0, Max = 10, SliderMin = 0, SliderMax = 1,
                   EnableIf = "!bypass")
    float wetLevel = 0.3f;
    ROCKS_PROPERTY(Edit, Category = "Routing", Min = 0, Max = 1, EnableIf = "!bypass")
    float dryLevel = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "General") bool bypass = false;

    Result<void> MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
