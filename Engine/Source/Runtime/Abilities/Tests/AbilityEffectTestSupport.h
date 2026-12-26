#pragma once

#include "AbilityTestSupport.h"

#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityDefinitionIssue.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityEffectEntry.generated.h>
#include <Abilities/AbilityEffectEntry.h>
#include <Abilities/AbilityInputIssue.h>
#include <Abilities/AbilityInputMap.generated.h>
#include <Abilities/AbilityInputMap.h>
#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKit.h>
#include <Abilities/AbilityKitAbility.generated.h>
#include <Abilities/AbilityKitEffect.generated.h>
#include <Abilities/AbilityKitIssue.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AttributeMagnitude.generated.h>
#include <Abilities/AttributeMagnitude.h>
#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/CallerMagnitude.generated.h>
#include <Abilities/CallerMagnitude.h>
#include <Abilities/EffectAdditional.generated.h>
#include <Abilities/EffectAdditional.h>
#include <Abilities/EffectCue.generated.h>
#include <Abilities/EffectCue.h>
#include <Abilities/EffectLink.generated.h>
#include <Abilities/EffectLink.h>
#include <Abilities/EffectMagnitude.generated.h>
#include <Abilities/EffectModifier.generated.h>
#include <Abilities/EffectModifier.h>
#include <Abilities/EffectQuery.h>
#include <Abilities/EffectRule.generated.h>
#include <Abilities/LeveledMagnitude.generated.h>
#include <Abilities/LeveledMagnitude.h>
#include <Abilities/TagEffectEntry.generated.h>
#include <Abilities/TagEffectEntry.h>
#include <Abilities/TagEffectIssue.h>
#include <Abilities/TagEffectTable.generated.h>
#include <Abilities/TagEffectTable.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <CurveAssets/CurveTableAsset.generated.h>
#include <CurveAssets/CurveTableAsset.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <Object/ObjectRefArray.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagTypes.h>
#include <Tags/Tag.h>
#include <Tags/TagQueryBuilder.h>

// 효과 에셋을 다루는 시험의 환경이다(Docs/Design/Abilities 11.4절). 객체를 만들거나 잇지 못하면
// Fatal이다.
namespace rocks::ability_test {

// 효과와 능력 에셋, 커브 테이블을 만드는 에셋 Registry 하나다. 태그는 State.Stunned.Long,
// State.Rooted, Team, Ability.Attack.Heavy, Ability.Attack.Light, Ability.Dash, Input.Primary,
// Input.Dash와 그 조상이다. shared를 주면 그
// 사전을 빌려 쓴다. World의 컴포넌트에 적용할 사본은 World와 같은 사전으로 만들어야 한다. World에서
// 이름으로 찾으려면 names도 World의 것을 준다. 쿠킹할 에셋이면 kind를 Cooked로 한다.
struct EffectScene {
    // 만든 순서대로 1부터 붙는 패키지 번호의 바탕이다.
    static constexpr uint64 FirstPackage = 0x41420000;
    static constexpr usize ObjectNameBytes = 24;

    explicit EffectScene(const tags::TagDictionary* shared = nullptr,
                         PackageKind kind = PackageKind::Editor,
                         NamePool* names = nullptr) noexcept;

    // 새 패키지를 만들고 그 대표 에셋을 type의 빈 에셋으로 한다. 다른 모듈의 시험도 자기 에셋을
    // 이렇게 만든다.
    ObjectHandle Representative(TypeId type) noexcept;

    // 새 패키지의 대표 에셋인 빈 효과(Instant)다.
    ObjectHandle Effect() noexcept {
        return Representative(TypeIdOf<AbilityEffect>());
    }

    // 새 패키지의 대표 에셋인 빈 태그 효과 테이블이다.
    ObjectHandle TagTable() noexcept {
        return Representative(TypeIdOf<TagEffectTable>());
    }

    // 새 패키지의 대표 에셋인 빈 능력 입력 표다.
    ObjectHandle InputMap() noexcept {
        return Representative(TypeIdOf<AbilityInputMap>());
    }

    // 새 패키지의 대표 에셋인 입력 액션이다.
    ObjectHandle Action() noexcept {
        return Representative(TypeIdOf<input::InputAction>());
    }

    // map에 항목을 더한다. 빈 액션과 빈 태그는 채우지 않는다.
    void AddInput(ObjectHandle map, ObjectHandle action, StringView tag) noexcept;

    // map의 확인과 취소의 액션을 정한다.
    void SetAnswers(ObjectHandle map, ObjectHandle confirm, ObjectHandle cancel) noexcept {
        AbilityInputMap& data = Get<AbilityInputMap>(map);
        Link<AbilityInputMap>(map, data.confirmAction, confirm);
        Link<AbilityInputMap>(map, data.cancelAction, cancel);
    }

    // 새 패키지의 대표 에셋인 빈 AbilityKit이다.
    ObjectHandle Kit() noexcept {
        return Representative(TypeIdOf<AbilityKit>());
    }

    // kit의 목록 끝에 항목을 더한다. 빈 에셋과 빈 태그는 채우지 않는다. 묶음을 또 더하면 앞의
    // 참조는 쓰지 못한다.
    AttributeSetEntry& AddKitSet(ObjectHandle kit, TypeId set) noexcept;
    void AddInitial(AttributeSetEntry& entry, StringView attribute, float value) noexcept;
    void AddKitEffect(ObjectHandle kit, ObjectHandle effect, float level = 1.0f) noexcept;
    void AddKitAbility(ObjectHandle kit, ObjectHandle ability, float level = 1.0f,
                       StringView inputTag = {}) noexcept;

    // 새 패키지의 대표 에셋인 능력 정의다. 클래스는 TestAbility다.
    ObjectHandle Definition() noexcept;

    AbilityDefinition& EditDefinition(ObjectHandle definition) noexcept {
        return Get<AbilityDefinition>(definition);
    }

    // definition의 parameters에 종류가 type인 멤버 name을 더한다. valueType은 종류가 요구하는
    // 타입이다. 값은 돌려준 묶음에 쓴다.
    PropertyBag& AddParameter(ObjectHandle definition, StringView name,
                              PropertyBagPropertyType type, TypeId valueType = {}) noexcept;

    // definition의 effects에 항목을 더한다. 빈 이름과 빈 효과는 채우지 않는다.
    void AddEffect(ObjectHandle definition, StringView name, ObjectHandle effect = {}) noexcept;

    void SetCost(ObjectHandle definition, ObjectHandle effect) noexcept {
        Link<AbilityDefinition>(definition, EditDefinition(definition).cost, effect);
    }

    void SetCooldown(ObjectHandle definition, ObjectHandle effect) noexcept {
        Link<AbilityDefinition>(definition, EditDefinition(definition).cooldown, effect);
    }

    // table에 항목을 더한다. 빈 태그와 빈 효과는 채우지 않는다.
    TagEffectEntry& AddTagEntry(ObjectHandle table, StringView tag, ObjectHandle effect = {},
                                StringView opposingTag = {},
                                ObjectHandle opposingEffect = {}) noexcept;

    // 새 패키지의 커브 테이블이다. 행 row는 레벨 1에서 low, 레벨 3에서 high다.
    ObjectHandle Table(StringView row, float low, float high) noexcept;

    // 같은 모양의 행을 접선이 있는 커브로 넣은 테이블이다. 한 테이블의 커브는 모두 한 종류다.
    ObjectHandle TangentTable(StringView row, float low, float high) noexcept;

    // owner의 하위 객체 T를 만든다.
    template <class T>
    ObjectHandle Sub(ObjectHandle owner) noexcept {
        StringBuilder<ObjectNameBytes> name(env.allocator);
        if (!name.TryAppendFormat("Object_{}", ++objects)) {
            platform::Fatal("Test object could not be named");
        }

        const ObjectHandle made = asset_test::Make<T>(assets, TypeIdOf<T>(), owner, name.View());
        if (made.IsNull()) {
            platform::Fatal("Test object could not be made");
        }

        return made;
    }

    // 살아 있는 객체다. 에셋 Registry가 그 객체를 버릴 때까지 쓴다.
    template <class T>
    T& Get(ObjectHandle handle) noexcept {
        T* const found = asset_test::Pointer<T>(assets, handle);
        if (found == nullptr) {
            platform::Fatal("Test asset object could not be read");
        }

        return *found;
    }

    AbilityEffect& Edit(ObjectHandle effect) noexcept {
        return Get<AbilityEffect>(effect);
    }

    // owner의 참조 칸 field를 target으로 바꾼다.
    template <class Owner, class Item>
    void Link(ObjectHandle owner, ObjectRef<Item>& field, ObjectHandle target) noexcept {
        const bool linked = asset_test::WithBorrow<Owner>(assets, owner, [&](Owner&) noexcept {
            return assets.SetReference(access, owner, field, target).IsOk();
        });
        if (!linked) {
            platform::Fatal("Test asset reference could not be set");
        }
    }

    // owner의 참조 목록 끝에 target을 더한다. 빈 handle도 더한다.
    template <class Owner, class Item>
    void Append(ObjectHandle owner, ObjectRefArray<Item>& list, ObjectHandle target) noexcept {
        const bool added = asset_test::WithBorrow<Owner>(assets, owner, [&](Owner&) noexcept {
            return assets.AddReference(access, owner, list, target).IsOk();
        });
        if (!added) {
            platform::Fatal("Test asset reference could not be added");
        }
    }

    // TestVitalsSet의 수치 attribute다.
    AttributeRef Vital(StringView attribute) noexcept;

    // effect에 규칙 T를 더한다.
    template <class T>
    T& AddRule(ObjectHandle effect) noexcept {
        const ObjectHandle made = Sub<T>(effect);
        Append<AbilityEffect>(effect, Edit(effect).rules, made);
        return Get<T>(made);
    }

    // 레벨과 상관없는 크기다.
    ObjectHandle Leveled(ObjectHandle effect, float value) noexcept;

    // 수치 attribute를 side에서 읽는 크기다.
    ObjectHandle FromAttribute(ObjectHandle effect, StringView attribute, AttributeCaptureSide side,
                               bool snapshot = false) noexcept;

    // effect에 수치 attribute의 변경을 더한다. magnitude가 비었으면 크기 1이다.
    ObjectHandle Modifier(ObjectHandle effect, StringView attribute, AttributeOp op,
                          ObjectHandle magnitude = {}) noexcept;

    // effect를 seconds 동안 붙는 효과로 바꾼다.
    void SetDuration(ObjectHandle effect, float seconds) noexcept;

    // 규칙의 질의 목록에 빈 질의를 더한다. 목록에 또 더하면 앞의 참조는 쓰지 못한다.
    EffectQuery& AddQuery(Array<EffectQuery>& queries) noexcept;

    // rule의 onApplied에 effect를 잇는 항목을 더한다.
    EffectLink& AddLink(EffectAdditional& rule, ObjectHandle effect) noexcept;

    void AddTag(tags::TagSet& out, StringView name) noexcept;

    // 이름이 name인 태그다. 빈 이름이면 빈 태그다.
    tags::Tag Tag(StringView name) const noexcept;

    Name Text(StringView text) noexcept;

    // 효과의 잘못들이다. 검사 자체가 실패하면 Fatal이다.
    Array<AbilityEffectIssue> Issues(ObjectHandle effect) noexcept;

    Array<AbilityDefinitionIssue> DefinitionIssues(ObjectHandle definition) noexcept;

    Result<SharedPtr<const AbilityTemplateSet>> BuildDefinition(ObjectHandle definition) noexcept {
        return BuildAbilityDefinitionTemplateSet(assets, access, definition, dictionary, memory);
    }

    Array<TagEffectIssue> TableIssues(ObjectHandle table) noexcept;

    Result<SharedPtr<const AbilityTemplateSet>> BuildTable(ObjectHandle table) noexcept {
        return BuildTagEffectTemplateSet(assets, access, table, dictionary, memory);
    }

    Result<SharedPtr<const AbilityTemplateSet>> Build(ObjectHandle effect) noexcept {
        return BuildAbilityTemplateSet(assets, access, effect, dictionary, memory);
    }

    Array<AbilityInputIssue> InputIssues(ObjectHandle map) noexcept;

    Result<SharedPtr<const AbilityTemplateSet>> BuildInputMap(ObjectHandle map) noexcept {
        return BuildAbilityInputMapTemplateSet(assets, access, map, dictionary, memory);
    }

    Array<AbilityKitIssue> KitIssues(ObjectHandle kit) noexcept;

    Result<SharedPtr<const AbilityTemplateSet>> BuildKit(ObjectHandle kit) noexcept {
        return BuildAbilityKitTemplateSet(assets, access, kit, dictionary, memory);
    }

    // 잘못이 없어야 하는 효과의 사본이다. 만들지 못하면 Fatal이다.
    SharedPtr<const AbilityTemplateSet> Built(ObjectHandle effect) noexcept;

    // 객체를 버린다. 그것을 가리키던 칸은 그대로다.
    void Discard(ObjectHandle handle) noexcept;

    asset_test::AssetEnv env;
    // 실행 사본이 쓰는 allocator다.
    test::NFailAllocator memory;
    // 빌린 사전이 없을 때의 사전이다.
    tags::TagDictionary ownDictionary;
    const tags::TagDictionary& dictionary;
    ObjectRegistry& assets;
    ObjectAccessContext access;
    PackageKind packageKind;
    // 만든 패키지들이다.
    Array<RootRef<Object>> packages;
    uint32 objects = 0;
};

} // namespace rocks::ability_test
