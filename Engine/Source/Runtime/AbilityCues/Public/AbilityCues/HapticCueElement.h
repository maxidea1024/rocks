#pragma once

#include <AbilityCues/CueElement.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 대상을 조종하는 플레이어의 패드를 떨게 하는 항목이다(UE FGameplayCueNotify_ForceFeedbackInfo —
// Docs/Design/Abilities 8.4절). 그 플레이어가 이 컴퓨터에 없으면 아무 일도 하지 않는다.
//
// 예(맞는 순간 한 번): effect = Haptic_Hit
// 예(불타는 동안): effect = Haptic_Burn, looping = true, 목록은 loop
ROCKS_CLASS(DisplayName = "Haptic")
class ROCKS_ABILITYCUES_API HapticCueElement final : public CueElement {
    ROCKS_GENERATED_BODY()

public:
    explicit HapticCueElement(Allocator& allocator) noexcept;
    ~HapticCueElement() noexcept;

    Result<UniquePtr<CueRuntimeElement>>
    CreateRuntimeElement(CueDataReader& reader) const noexcept override;

    ROCKS_PROPERTY(Edit, AssetBundles = "Cue", Category = "Haptic")
    SoftObjectRef<input::HapticEffectAsset> effect;
    // 끌 때까지 되풀이한다. 켜 두는 목록에만 둔다.
    ROCKS_PROPERTY(Edit, Category = "Haptic") bool looping = false;
    // 적으면 그 플레이어가 같은 이름으로 내던 진동을 바꿔 친다. 비우면 겹쳐 낸다.
    ROCKS_PROPERTY(Edit, Category = "Haptic") String playbackTag;
};

} // namespace rocks
