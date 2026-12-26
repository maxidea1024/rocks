#pragma once

#include <AbilityCues/CueElement.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeSystem.h>

namespace rocks {

// Plume 이펙트를 내는 항목이다(UE FGameplayCueNotify_ParticleInfo — Docs/Design/Abilities 8.4절).
// 한 번짜리 목록에서는 끝나면 스스로 사라진다. 켜 두는 목록에서는 끌 때 새 입자를 멈추고, 남은
// 입자가 사라지면 없어진다.
//
// 예(맞은 세기만큼 튀는 피): system = Blood_Splash, magnitudeVariable = "Amount"
ROCKS_CLASS(DisplayName = "Effect")
class ROCKS_ABILITYCUES_API EffectCueElement final : public CueElement {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectCueElement(Allocator& allocator) noexcept;
    ~EffectCueElement() noexcept;

    Result<UniquePtr<CueRuntimeElement>>
    CreateRuntimeElement(CueDataReader& reader) const noexcept override;

    ROCKS_PROPERTY(Edit, AssetBundles = "Cue", Category = "Effect")
    SoftObjectRef<PlumeSystem> system;
    // 신호의 정규화한 크기(0–1)를 받을 User 변수(실수)다. 비면 넣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Effect",
                   Help = "Float User parameter that receives the cue magnitude.")
    String magnitudeVariable;
};

} // namespace rocks
