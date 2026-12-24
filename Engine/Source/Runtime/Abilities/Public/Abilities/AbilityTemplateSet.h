#pragma once

#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/TagEffectIssue.h>
#include <Abilities/TagEffectTemplate.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

namespace tags {
class TagDictionary;
} // namespace tags

// 에셋 하나에서 닿는 효과 모두의 실행 사본이다(Docs/Design/Abilities 3.4절). 에셋은 효과나 태그
// 효과 테이블이다(5.7절). 효과끼리는 이 안의 번호로 가리키므로 서로를 가리켜도 된다. 에셋을
// 가리키지 않아 만든 뒤에는 에셋을 놓아도 된다. 태그는 만들 때 준 사전의 번호라 그 사전보다 오래
// 살지 못한다.
//
// 스레드: 불변이라 어느 스레드에서도 읽는다.
class ROCKS_ABILITIES_API AbilityTemplateSet {
public:
    // 효과 에셋으로 만든 사본에서 그 효과의 번호다. 테이블로 만든 사본에는 뿌리가 없다.
    static constexpr uint32 Root = 0;

    AbilityTemplateSet(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : dictionary_(&dictionary), effects_(allocator), tagEffects_(allocator) {
    }

    AbilityTemplateSet(const AbilityTemplateSet&) = delete;
    AbilityTemplateSet& operator=(const AbilityTemplateSet&) = delete;

    Span<const AbilityEffectTemplate> Effects() const noexcept {
        return effects_.View();
    }

    // 번호 index의 효과다. 범위 안이어야 한다(아니면 Fatal).
    const AbilityEffectTemplate& Effect(uint32 index) const noexcept {
        return effects_[index];
    }

    // 태그 효과 테이블의 항목이다. 효과 에셋으로 만든 사본이면 비었다.
    Span<const TagEffectTemplate> TagEffects() const noexcept {
        return tagEffects_.View();
    }

    // 태그 번호의 사전이다. 다른 사전을 쓰는 컴포넌트에는 적용할 수 없다.
    const tags::TagDictionary& Dictionary() const noexcept {
        return *dictionary_;
    }

private:
    friend class AbilityTemplateBuilder;

    const tags::TagDictionary* dictionary_;
    Array<AbilityEffectTemplate> effects_;
    Array<TagEffectTemplate> tagEffects_;
};

// 효과 에셋 effect의 실행 사본을 만든다. 닿는 효과의 잘못까지 모두 Error로 알린 뒤
// InvalidArgument다. 틀린 줄만 빼고 만들지 않는다. dictionary와 allocator는 사본보다 오래 살아야
// 한다. 붙은 효과가 사본을 쥐므로 World가 끝날 때까지라고 보면 된다. 오류:
// 위와 에셋을 읽지 못함, 할당 실패.
//
// 사용 예:
//   auto made = BuildAbilityTemplateSet(assets, access, effect, dictionary, allocator);
//   if (!made) { return made.Error(); }
//   const AbilityEffectTemplate& burn = made.Value()->Effect(AbilityTemplateSet::Root);
ROCKS_ABILITIES_API Result<SharedPtr<const AbilityTemplateSet>>
BuildAbilityTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                        ObjectHandle effect, const tags::TagDictionary& dictionary,
                        Allocator& allocator) noexcept;

// 효과 하나의 잘못을 모두 out 끝에 더한다. 늘지 않으면 맞는 효과다. out에 이미 있던 것은 그대로
// 둔다. 이 효과가 가리키는 다른 효과의 잘못은 보지 않는다. 로그를 남기지 않는다. 오류: 에셋을 읽지
// 못함, 할당 실패.
//
// 사용 예(쿠킹 검사):
//   Array<AbilityEffectIssue> issues(allocator);
//   if (auto checked = ValidateAbilityEffect(assets, access, effect, dictionary, issues);
//       !checked) {
//       return checked;
//   }
ROCKS_ABILITIES_API Result<void> ValidateAbilityEffect(ObjectRegistry& assets,
                                                       const ObjectAccessContext& access,
                                                       ObjectHandle effect,
                                                       const tags::TagDictionary& dictionary,
                                                       Array<AbilityEffectIssue>& out) noexcept;

// 태그 효과 테이블 table과 그것이 가리키는 효과 모두의 실행 사본을 만든다(5.7절). 계약과 오류는
// BuildAbilityTemplateSet과 같다. 테이블이 가리키는 효과의 잘못도 Error로 알린다.
ROCKS_ABILITIES_API Result<SharedPtr<const AbilityTemplateSet>>
BuildTagEffectTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                          ObjectHandle table, const tags::TagDictionary& dictionary,
                          Allocator& allocator) noexcept;

// 태그 효과 테이블의 잘못을 모두 out 끝에 더한다. 계약과 오류는 ValidateAbilityEffect와 같다.
ROCKS_ABILITIES_API Result<void> ValidateTagEffectTable(ObjectRegistry& assets,
                                                        const ObjectAccessContext& access,
                                                        ObjectHandle table,
                                                        const tags::TagDictionary& dictionary,
                                                        Array<TagEffectIssue>& out) noexcept;

} // namespace rocks
