#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AttributeKey.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Tags/ResolvedTagRequirements.h>

namespace rocks {

// 효과를 고르는 조건의 실행 값이다(UE FGameplayEffectQuery — Docs/Design/Abilities 5.4절). 채운
// 칸을 모두 만족해야 한다. 모두 비면 아무것도 고르지 않는다. 모든 효과는 All()이다.
//
// 사용 예(이 마법사가 건 둔화를 지운다):
//   auto query = abilities.MakeEffectQuery();
//   if (!query) { return Result<uint32>::Failure(query.Error()); }
//   query.Value().effect = slow.asset;
//   query.Value().instigator = wizard;
//   return abilities.RemoveEffects(query.Value());
//
// 태그 사전보다 오래 살지 못한다.
struct ROCKS_ABILITIES_API AbilityEffectQuery {
    AbilityEffectQuery(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : owningTags(dictionary, allocator), assetTags(dictionary, allocator),
          sourceTags(dictionary, allocator), ignored(allocator) {
    }

    // 모든 효과를 고른다. 칸을 더 채우면 그것도 만족해야 한다.
    static AbilityEffectQuery All(const tags::TagDictionary& dictionary,
                                  Allocator& allocator) noexcept;

    // 아무것도 고르지 않는지다. ignored는 고르는 조건이 아니다.
    bool IsEmpty() const noexcept;

    // source와 같은 질의로 바꾼다. 태그 조건은 같은 사전의 것이어야 한다(아니면 Fatal). 오류: 할당
    // 실패. 실패하면 일부만 베낀 것일 수 있으므로 버린다.
    Result<void> TryCopyFrom(const AbilityEffectQuery& source) noexcept;

    // 칸의 뜻은 EffectQuery와 같다.
    tags::ResolvedTagRequirements owningTags;
    tags::ResolvedTagRequirements assetTags;
    tags::ResolvedTagRequirements sourceTags;
    AttributeKey attribute{};
    AssetId effect{};
    // 적용 문맥의 객체다.
    ObjectHandle sourceObject{};
    ObjectHandle instigator{};
    // 고르지 않을 효과다.
    Array<AbilityEffectHandle> ignored;
    // 조건이 없는 효과도 고른다.
    bool all = false;
};

} // namespace rocks
