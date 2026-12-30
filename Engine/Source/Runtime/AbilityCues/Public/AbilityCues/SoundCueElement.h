#pragma once

#include <AbilityCues/CueElement.h>
#include <AbilityCues/CueStrength.h>
#include <AudioAssets/SoundSource.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 소리를 내는 항목이다(UE FGameplayCueNotify_SoundInfo — Docs/Design/Abilities 8.4절). 되풀이하는
// 소리는 켜 두는 목록에만 둔다. 끌 때 fadeOutMs에 걸쳐 줄어든다.
//
// 예(세게 맞을수록 크고 낮은 소리): sound = Hit_Metal, volume = {0.4, 1}, pitch = {1.1, 0.9}
ROCKS_CLASS(DisplayName = "Sound")
class ROCKS_ABILITYCUES_API SoundCueElement final : public CueElement {
    ROCKS_GENERATED_BODY()

public:
    static constexpr float DefaultFadeOutMs = 500.0f;
    static constexpr float MaxFadeOutMs = 60000.0f;

    explicit SoundCueElement(Allocator& allocator) noexcept;
    ~SoundCueElement() noexcept;

    Result<UniquePtr<CueRuntimeElement>>
    CreateRuntimeElement(CueDataReader& reader) const noexcept override;

    ROCKS_PROPERTY(Edit, AssetBundles = "Cue", Category = "Sound") SoftObjectRef<SoundSource> sound;
    // 소리 에셋의 음량에 곱한다. 0–4다.
    ROCKS_PROPERTY(Edit, Category = "Sound") CueStrength volume {};
    // 소리 에셋의 음높이에 곱한다. 0.4–2다.
    ROCKS_PROPERTY(Edit, Category = "Sound") CueStrength pitch {};
    // 끌 때 줄어드는 시간(ms)이다.
    ROCKS_PROPERTY(Edit, Category = "Sound", Min = 0, Max = 60000, Units = "Milliseconds")
    float fadeOutMs = DefaultFadeOutMs;
};

} // namespace rocks
