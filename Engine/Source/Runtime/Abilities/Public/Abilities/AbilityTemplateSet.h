#pragma once

#include <Abilities/AbilityDefinitionIssue.h>
#include <Abilities/AbilityDefinitionTemplate.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AbilityInputIssue.h>
#include <Abilities/AbilityInputTemplate.h>
#include <Abilities/AbilityKitIssue.h>
#include <Abilities/AbilityKitTemplate.h>
#include <Abilities/TagEffectIssue.h>
#include <Abilities/TagEffectTemplate.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagIdSet.h>

namespace rocks {

class AssetManager;
struct ObjectAccessContext;
class ObjectRegistry;

namespace tags {
class TagDictionary;
} // namespace tags

// 에셋 하나와 거기서 닿는 효과와 능력 모두의 실행 사본이다(Docs/Design/Abilities 3.4절). 에셋은
// 효과나 태그 효과 테이블(5.7절), 능력 정의(6.1절), 능력 입력 표(6.7절), AbilityKit(11.2.1절)이다.
// 이 안의 번호로 가리키므로 서로를 가리켜도 된다. 에셋을 가리키지 않아 만든 뒤에는 에셋을 놓아도
// 된다. 태그는 만들 때 준 사전의 번호라 그 사전보다 오래 살지 못한다.
//
// 스레드: 불변이라 어느 스레드에서도 읽는다.
class ROCKS_ABILITIES_API AbilityTemplateSet {
public:
    // 효과 에셋으로 만든 사본에서는 그 효과의, 능력 정의로 만든 사본에서는 그 능력의 번호다.
    static constexpr uint32 Root = 0;

    AbilityTemplateSet(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : dictionary_(&dictionary), effects_(allocator), abilities_(allocator),
          tagEffects_(allocator), inputs_(allocator), cueTags_(dictionary, allocator) {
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

    // 태그 효과 테이블의 항목이다. 다른 에셋으로 만든 사본이면 비었다.
    Span<const TagEffectTemplate> TagEffects() const noexcept {
        return tagEffects_.View();
    }

    // 능력 입력 표가 듣는 액션이다. 확인, 취소, 항목의 순서다. 다른 에셋으로 만든 사본이면 비었다.
    Span<const AbilityInputTemplate> Inputs() const noexcept {
        return inputs_.View();
    }

    // 뿌리의 능력 정의다. 다른 에셋으로 만든 사본이면 null이다. 이 사본만큼 산다.
    const AbilityDefinitionTemplate* Ability() const noexcept {
        return rootsAbility_ ? &abilities_[Root] : nullptr;
    }

    // 뿌리의 AbilityKit이다. 다른 에셋으로 만든 사본이면 null이다. 이 사본만큼 산다.
    const AbilityKitTemplate* Kit() const noexcept {
        return kit_.HasValue() ? &kit_.Value() : nullptr;
    }

    // 뿌리에서 닿는 능력 모두다. 효과가 주는 능력도 든다(5.9절).
    Span<const AbilityDefinitionTemplate> Abilities() const noexcept {
        return abilities_.View();
    }

    // 번호 index의 능력이다. 범위 안이어야 한다(아니면 Fatal).
    const AbilityDefinitionTemplate& Ability(uint32 index) const noexcept {
        return abilities_[index];
    }

    // 이 안의 효과와 능력이 보낼 수 있는 연출 신호의 태그다(8.5절). 효과의 cues와 능력 정의의
    // extraCues를 모은 것이다.
    const tags::TagIdSet& CueTags() const noexcept {
        return cueTags_;
    }

    // 태그 번호의 사전이다. 다른 사전을 쓰는 컴포넌트에는 적용할 수 없다.
    const tags::TagDictionary& Dictionary() const noexcept {
        return *dictionary_;
    }

private:
    friend class AbilityTemplateBuilder;

    const tags::TagDictionary* dictionary_;
    Array<AbilityEffectTemplate> effects_;
    Array<AbilityDefinitionTemplate> abilities_;
    Array<TagEffectTemplate> tagEffects_;
    Array<AbilityInputTemplate> inputs_;
    Optional<AbilityKitTemplate> kit_;
    tags::TagIdSet cueTags_;
    bool rootsAbility_ = false;
};

// 효과 에셋 effect의 실행 사본을 만든다. 닿는 효과와 능력의 잘못까지 모두 Error로 알린 뒤
// InvalidArgument다. 틀린 줄만 빼고 만들지 않는다. dictionary와 allocator는 사본보다 오래 살아야
// 한다. 붙은 효과가 사본을 쥐므로 World가 끝날 때까지라고 보면 된다. 오류:
// 위와 에셋을 읽지 못함, 할당 실패.
//
// 사본의 name은 에셋의 이름이다. 패키지의 대표 에셋은 이름이 없으므로 manager가 아는 경로이고,
// 그것도 없으면 에셋 id다. 예: "/Game/Abilities/Burn".
//
// 사용 예:
//   auto made = BuildAbilityTemplateSet(assets, access, effect, dictionary, allocator);
//   if (!made) { return made.Error(); }
//   const AbilityEffectTemplate& burn = made.Value()->Effect(AbilityTemplateSet::Root);
ROCKS_ABILITIES_API Result<SharedPtr<const AbilityTemplateSet>>
BuildAbilityTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                        ObjectHandle effect, const tags::TagDictionary& dictionary,
                        Allocator& allocator, const AssetManager* manager = nullptr) noexcept;

// 효과 하나의 잘못을 모두 out 끝에 더한다. 늘지 않으면 맞는 효과다. out에 이미 있던 것은 그대로
// 둔다. 이 효과가 가리키는 다른 효과나 능력의 잘못은 보지 않는다. 로그를 남기지 않는다. 오류:
// 에셋을 읽지 못함, 할당 실패.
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
                          Allocator& allocator, const AssetManager* manager = nullptr) noexcept;

// 태그 효과 테이블의 잘못을 모두 out 끝에 더한다. 계약과 오류는 ValidateAbilityEffect와 같다.
ROCKS_ABILITIES_API Result<void> ValidateTagEffectTable(ObjectRegistry& assets,
                                                        const ObjectAccessContext& access,
                                                        ObjectHandle table,
                                                        const tags::TagDictionary& dictionary,
                                                        Array<TagEffectIssue>& out) noexcept;

// 능력 정의 definition의 실행 사본을 만든다(6.1절). 계약과 오류는 BuildAbilityTemplateSet과 같다.
ROCKS_ABILITIES_API Result<SharedPtr<const AbilityTemplateSet>>
BuildAbilityDefinitionTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                                  ObjectHandle definition, const tags::TagDictionary& dictionary,
                                  Allocator& allocator,
                                  const AssetManager* manager = nullptr) noexcept;

// 능력 정의의 잘못을 모두 out 끝에 더한다. 계약과 오류는 ValidateAbilityEffect와 같다.
ROCKS_ABILITIES_API Result<void>
ValidateAbilityDefinition(ObjectRegistry& assets, const ObjectAccessContext& access,
                          ObjectHandle definition, const tags::TagDictionary& dictionary,
                          Array<AbilityDefinitionIssue>& out) noexcept;

// 능력 입력 표 map의 실행 사본을 만든다(6.7절). 계약과 오류는 BuildAbilityTemplateSet과 같다.
ROCKS_ABILITIES_API Result<SharedPtr<const AbilityTemplateSet>>
BuildAbilityInputMapTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                                ObjectHandle map, const tags::TagDictionary& dictionary,
                                Allocator& allocator,
                                const AssetManager* manager = nullptr) noexcept;

// 능력 입력 표의 잘못을 모두 out 끝에 더한다. 계약과 오류는 ValidateAbilityEffect와 같다.
ROCKS_ABILITIES_API Result<void> ValidateAbilityInputMap(ObjectRegistry& assets,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle map,
                                                         const tags::TagDictionary& dictionary,
                                                         Array<AbilityInputIssue>& out) noexcept;

// AbilityKit 에셋 kit과 그것이 주는 효과와 능력 모두의 실행 사본을 만든다(11.2.1절). 계약과 오류는
// BuildAbilityTemplateSet과 같다. 효과와 능력의 잘못도 Error로 알린다.
ROCKS_ABILITIES_API Result<SharedPtr<const AbilityTemplateSet>>
BuildAbilityKitTemplateSet(ObjectRegistry& assets, const ObjectAccessContext& access,
                           ObjectHandle kit, const tags::TagDictionary& dictionary,
                           Allocator& allocator, const AssetManager* manager = nullptr) noexcept;

// AbilityKit 에셋의 잘못을 모두 out 끝에 더한다. 계약과 오류는 ValidateAbilityEffect와 같다.
ROCKS_ABILITIES_API Result<void>
ValidateAbilityKit(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle kit,
                   const tags::TagDictionary& dictionary, Array<AbilityKitIssue>& out) noexcept;

} // namespace rocks
