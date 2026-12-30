#pragma once

#include <AudioAssets/Modulation/ControlParameter.h>

// 제어 매개변수 — dB, 곱(Docs/Design/AudioSystem 3.53.2절, UE USoundModulationParameterVolume).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlVolumeParameter final : public ControlParameter {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlVolumeParameter(Allocator& allocator) noexcept : ControlParameter(allocator) {
    }

    // dB 바닥(≤ 0 — UE MinVolume)과 clamp를 끈 때의 상한(≥ 바닥 — UE VolumeLimit)이다.
    ROCKS_PROPERTY(Edit, Category = "General", DisplayName = "Min Volume (dB)", Max = 0)
    float minVolumeDb = -100.0f;
    ROCKS_PROPERTY(Edit, Category = "General", DisplayName = "Volume Limit (dB)")
    float volumeLimitDb = 20.0f;

    audio::ControlParameterValues Values() const noexcept override;
};

} // namespace rocks
