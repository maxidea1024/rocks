#pragma once

#include <AudioAssets/BusEffectPreset.h>
#include <Core/Containers/Array.h>

// 버스 EQ 프리셋이다(Docs/Design/AudioSystem 3.47.6절, UE USubmixEffectSubmixEQPreset — 밴드 배열,
// 8개 상한 — 07장).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API BusEqPreset final : public BusEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit BusEqPreset(Allocator& allocator) noexcept
        : BusEffectPreset(allocator), bands(allocator) {
    }

    // EQ 밴드다(UE EQBands — 켠 밴드만 건다, audio::MaxEqBands 이하).
    ROCKS_PROPERTY(Edit, Category = "Bus Effect|Preset") Array<BusEqBand> bands;

    Result<void> MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
