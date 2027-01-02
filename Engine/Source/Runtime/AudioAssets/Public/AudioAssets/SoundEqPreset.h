#pragma once

#include <AudioAssets/BusEffectTypes.h>
#include <AudioAssets/SoundEffectPreset.h>
#include <Core/Containers/Array.h>

// 소리마다 거는 EQ 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE USourceEffectEQPreset). 밴드는
// 버스 EQ의 것과 같다(UE FSourceEffectEQBand도 기본값과 범위가 같다).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundEqPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundEqPreset(Allocator& allocator) noexcept
        : SoundEffectPreset(allocator), bands(allocator) {
    }

    // EQ 밴드다(UE EQBands — 켠 밴드만 건다, audio::MaxEqBands 이하).
    ROCKS_PROPERTY(Edit, Category = "Sound Effect|Preset", DisplayName = "EQ Bands")
    Array<BusEqBand> bands;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
