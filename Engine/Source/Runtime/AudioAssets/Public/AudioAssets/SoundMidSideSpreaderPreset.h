#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 stereo 너비 프리셋이다. stereo 소리에만 걸린다(Docs/Design/AudioSystem 3.72.4절, UE
// USourceEffectMidSideSpreaderPreset).
namespace rocks {

// 두 채널이 뜻하는 것이다(UE EStereoChannelMode — 순서 그대로).
ROCKS_ENUM()
enum class SoundStereoChannelMode : uint8 {
    MidSide,
    LeftRight
};

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundMidSideSpreaderPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundMidSideSpreaderPreset(Allocator& allocator) noexcept
        : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Mid-Side Spreader", DisplayName = "Spread Amount", Min = 0,
                   Max = 1)
    float spread = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Mid-Side Spreader", DisplayName = "Input Mode")
    SoundStereoChannelMode inputMode = SoundStereoChannelMode::LeftRight;
    ROCKS_PROPERTY(Edit, Category = "Mid-Side Spreader", DisplayName = "Output Mode")
    SoundStereoChannelMode outputMode = SoundStereoChannelMode::LeftRight;
    ROCKS_PROPERTY(Edit, Category = "Mid-Side Spreader", DisplayName = "Equal Power")
    bool equalPower = false;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
