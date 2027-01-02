#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 좌우 자리 프리셋이다. stereo 소리에만 걸린다(Docs/Design/AudioSystem 3.72.4절, UE
// USourceEffectPannerPreset).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundPannerPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundPannerPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Panner", DisplayName = "Spread", Min = -1, Max = 1)
    float spread = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Panner", DisplayName = "Pan", Min = -1, Max = 1)
    float pan = 0.0f;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
