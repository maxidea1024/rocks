#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 stereo delay 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE
// USourceEffectStereoDelayPreset).
namespace rocks {

// 메아리가 되먹는 길이다(UE EStereoDelaySourceEffect — 순서 그대로).
ROCKS_ENUM()
enum class SoundStereoDelayMode : uint8 {
    Normal,
    Cross,
    PingPong
};

// 필터 종류다(UE EStereoDelayFiltertype — 순서 그대로).
ROCKS_ENUM()
enum class SoundStereoDelayFilterType : uint8 {
    LowPass,
    HighPass,
    BandPass,
    Notch
};

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundStereoDelayPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundStereoDelayPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Stereo Delay", DisplayName = "Mode")
    SoundStereoDelayMode mode = SoundStereoDelayMode::PingPong;
    ROCKS_PROPERTY(Edit, Category = "Stereo Delay", DisplayName = "Delay Time (ms)", Min = 0,
                   Max = 2000)
    float delayMs = 500.0f;
    ROCKS_PROPERTY(Edit, Category = "Stereo Delay", DisplayName = "Feedback", Min = 0, Max = 1)
    float feedback = 0.1f;
    ROCKS_PROPERTY(Edit, Category = "Stereo Delay", DisplayName = "Delay Ratio", Min = -1, Max = 1)
    float delayRatio = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Stereo Delay", DisplayName = "Wet Level", Min = 0, Max = 1)
    float wetLevel = 0.4f;
    ROCKS_PROPERTY(Edit, Category = "Stereo Delay", DisplayName = "Dry Level", Min = 0, Max = 1)
    float dryLevel = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Enabled")
    bool filterEnabled = false;
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Type", EnableIf = "filterEnabled")
    SoundStereoDelayFilterType filterType = SoundStereoDelayFilterType::LowPass;
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Cutoff Frequency (Hz)", Min = 20,
                   Max = 20000, EnableIf = "filterEnabled")
    float filterCutoffHz = 20000.0f;
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Resonance (Q)", Min = 0.5, Max = 10,
                   EnableIf = "filterEnabled")
    float filterQ = 2.0f;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
