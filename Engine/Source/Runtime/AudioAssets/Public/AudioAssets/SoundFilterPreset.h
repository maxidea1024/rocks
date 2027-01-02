#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 필터 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE USourceEffectFilterPreset).
namespace rocks {

// 필터 회로다(UE ESourceEffectFilterCircuit — 순서 그대로).
ROCKS_ENUM()
enum class SoundFilterCircuit : uint8 {
    // 완만하다(octave마다 6 dB). low-pass와 high-pass만 된다.
    OnePole,
    StateVariable,
    // 가파르다(octave마다 24 dB). band-stop은 없다.
    Ladder
};

// 필터 종류다(UE ESourceEffectFilterType — 순서 그대로).
ROCKS_ENUM()
enum class SoundFilterType : uint8 {
    LowPass,
    HighPass,
    BandPass,
    BandStop
};

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundFilterPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundFilterPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Circuit")
    SoundFilterCircuit circuit = SoundFilterCircuit::StateVariable;
    // 회로가 지원하지 않는 종류면 체인을 만들 때 InvalidArgument다(UE는 low-pass로 낸다 — 07장).
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Type")
    SoundFilterType type = SoundFilterType::LowPass;
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Cutoff Frequency (Hz)", Min = 20,
                   SliderMax = 12000)
    float cutoffHz = 800.0f;
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Resonance (Q)", Min = 0.5, Max = 10)
    float q = 2.0f;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
