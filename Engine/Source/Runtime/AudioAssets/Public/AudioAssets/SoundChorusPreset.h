#pragma once

#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 chorus 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE USourceEffectChorusPreset).
// 기본값은 UE 설정 struct의 것이다(UE 에셋은 오타로 깊이 0, 퍼짐 1이다 — 07장).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundChorusPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundChorusPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    // 지연이 움직이는 폭이다(1이면 5–50 ms).
    ROCKS_PROPERTY(Edit, Category = "Chorus", Min = 0, Max = 1) float depth = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Chorus", DisplayName = "Frequency (Hz)", Min = 0,
                   SliderMax = 5)
    float frequency = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Chorus", Min = 0, Max = 1) float feedback = 0.3f;
    ROCKS_PROPERTY(Edit, Category = "Chorus", Min = 0, Max = 1) float wetLevel = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Chorus", Min = 0, Max = 1) float dryLevel = 0.5f;
    // 왼쪽과 오른쪽의 속도를 벌린다.
    ROCKS_PROPERTY(Edit, Category = "Chorus", Min = 0, Max = 1) float spread = 0.0f;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
