#pragma once

#include <AudioAssets/BusEffectPreset.h>

// 버스 delay 프리셋이다(Docs/Design/AudioSystem 3.47.4·3.47.6절, UE USubmixEffectDelayPreset —
// FSubmixEffectDelaySettings 필드·기본값).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API BusDelayPreset final : public BusEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit BusDelayPreset(Allocator& allocator) noexcept : BusEffectPreset(allocator) {
    }

    // 지연선 최대 길이(ms — 바꾸면 장치가 효과를 새로 만든다), 길이 옮김 시간(ms), 길이(ms)다.
    ROCKS_PROPERTY() float maximumDelayMs = 2000.0f;
    ROCKS_PROPERTY() float interpolationMs = 400.0f;
    ROCKS_PROPERTY() float delayMs = 1000.0f;

    Result<void> MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
