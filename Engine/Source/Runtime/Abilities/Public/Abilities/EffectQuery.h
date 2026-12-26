#pragma once

#include <Abilities/AbilityEffect.h>
#include <Abilities/AttributeRef.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Tags/TagRequirements.h>

namespace rocks {

// 효과 에셋을 고르는 조건이다(UE FGameplayEffectQuery — Docs/Design/Abilities 5.4절). 적은 칸을
// 모두 만족해야 한다. 모두 비면 아무것도 고르지 않으므로 데이터의 잘못이다. 실행할 때는
// AbilityEffectQuery로 푼다.
//
// 예: 화상 면역은 owningTags.required = [State.Burning]이다.
ROCKS_STRUCT()
struct EffectQuery {
    ROCKS_GENERATED_BODY()

    explicit EffectQuery(Allocator& allocator) noexcept
        : owningTags(allocator), assetTags(allocator), sourceTags(allocator), effect(allocator) {
    }

    // 효과 자신의 태그(EffectAssetTags)와 대상에 주는 태그(EffectGrantedTags)를 합쳐 본다.
    ROCKS_PROPERTY(Edit, Category = "Query") tags::TagRequirements owningTags;
    // 효과 자신의 태그만 본다.
    ROCKS_PROPERTY(Edit, Category = "Query") tags::TagRequirements assetTags;
    // 효과를 쓴 쪽의 태그를 본다. 효과 자신의 태그도 든다.
    ROCKS_PROPERTY(Edit, Category = "Query") tags::TagRequirements sourceTags;
    // 이 수치를 바꾸는 효과만 고른다.
    ROCKS_PROPERTY(Edit, Category = "Query") AttributeRef attribute;
    // 이 효과만 고른다. 에셋을 읽지 않고 id만 견준다.
    ROCKS_PROPERTY(Edit, Category = "Query") SoftObjectRef<AbilityEffect> effect;
};

} // namespace rocks
