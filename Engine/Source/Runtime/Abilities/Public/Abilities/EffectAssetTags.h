#pragma once

#include <Abilities/EffectRule.h>
#include <Tags/Tag.h>

namespace rocks {

// 효과 자신의 태그다(UE UAssetTagsGameplayEffectComponent — Docs/Design/Abilities 5.2절). 대상에게
// 주지 않는다. 질의와 면역이 보고, 태그 조건에서는 원본의 태그와 함께 본다. 예: Damage.Fire.
ROCKS_CLASS(DisplayName = "Asset Tags")
class ROCKS_ABILITIES_API EffectAssetTags final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectAssetTags(Allocator& allocator) noexcept
        : EffectRule(allocator), tags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagSet tags;
};

} // namespace rocks
