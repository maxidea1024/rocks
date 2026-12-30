#pragma once

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <WorldConditions/Tests/WorldConditionTestSupport.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Text/StringBuilder.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.generated.h>
#include <SmartObjects/SmartObjectConditionSchema.generated.h>
#include <SmartObjects/SmartObjectDefinition.generated.h>
#include <SmartObjects/SmartObjectDefinition.h>
#include <SmartObjects/SmartObjectSlotDefinition.generated.h>
#include <SmartObjects/SmartObjectSlotDefinition.h>
#include <SmartObjects/SmartObjectTemplate.h>
#include <SmartObjectsTestFixtures/TestMoveOnlyData.generated.h>
#include <SmartObjectsTestFixtures/TestMoveOnlyData.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.generated.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.h>
#include <SmartObjectsTestFixtures/TestRuntimeBehavior.h>
#include <SmartObjectsTestFixtures/TestSitBehavior.generated.h>
#include <SmartObjectsTestFixtures/TestSitBehavior.h>
#include <SmartObjectsTestFixtures/TestSlotBehavior.generated.h>
#include <SmartObjectsTestFixtures/TestSlotBehavior.h>
#include <SmartObjectsTestFixtures/TestSlotData.generated.h>
#include <SmartObjectsTestFixtures/TestSlotData.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagQueryBuilder.h>

// SmartObjects 시험 공용 환경이다(Docs/Design/SmartObject 3.7절): 태그 사전, 정의와 그 하위 객체
// 만들기. 로그와 실패를 넣는 allocator는 WorldConditions 시험의 것을 쓴다.
namespace rocks::smart_object_test {

using smart_object_fixture::TestMoveOnlyData;
using smart_object_fixture::TestOtherBehavior;
using smart_object_fixture::TestRuntimeBehavior;
using smart_object_fixture::TestSitBehavior;
using smart_object_fixture::TestSlotBehavior;
using smart_object_fixture::TestSlotData;
using world_condition_fixture::TestConditionProbe;
using world_condition_fixture::TestWorldCondition;
using world_condition_test::ConditionAllocator;
using world_condition_test::ConditionLogs;

// C++ 태그와, 서로 관계없는 Sit·Sleep·Guard·Player, 부모가 있는 Sit.Bench, 끄는 까닭으로 쓸
// Why.A부터 Why.P까지 16개다.
struct SmartObjectTags {
    SmartObjectTags() noexcept : dictionary(allocator) {
        tags::TagDictionaryBuilder builder(allocator);
        StringBuilder<256> report(allocator);
        built = builder.TryAddRegisteredNatives().IsOk() &&
                builder
                    .TryAddText(R"({ tags: [ { name: "Sit" }, { name: "Sit.Bench" },
                                    { name: "Sleep" }, { name: "Guard" }, { name: "Player" },
                                    { name: "Why.A" }, { name: "Why.B" }, { name: "Why.C" },
                                    { name: "Why.D" }, { name: "Why.E" }, { name: "Why.F" },
                                    { name: "Why.G" }, { name: "Why.H" }, { name: "Why.I" },
                                    { name: "Why.J" }, { name: "Why.K" }, { name: "Why.L" },
                                    { name: "Why.M" }, { name: "Why.N" }, { name: "Why.O" },
                                    { name: "Why.P" } ] })",
                                "Test.json5")
                    .IsOk() &&
                builder.TryBuild(dictionary, report).IsOk();
    }

    tags::Tag Tag(StringView name) const noexcept {
        return tags::Tag{dictionary.IdOf(dictionary.Find(name))};
    }

    // name 하나를 가진 집합이다(빈 이름이면 빈 집합).
    tags::TagIdSet Set(StringView name) noexcept {
        tags::TagIdSet set(dictionary, allocator);
        if (!name.IsEmpty() && !set.TryAdd(dictionary.Find(name))) {
            platform::Fatal("Test tag set could not be filled");
        }

        return set;
    }

    SystemAllocator allocator;
    tags::TagDictionary dictionary;
    bool built = false;
};

// 정의 에셋 하나와 그 하위 객체를 만드는 환경이다.
struct DefinitionScene {
    static constexpr uint64 DefinitionId = 0x534d4f00;
    static constexpr usize ObjectNameCapacity = 16;

    // 모듈 타입을 등록하고 빈 정의(정책·스키마 없음)를 kind 패키지의 대표 에셋으로 만든다
    // (SmartObjectTestSupport.cpp).
    explicit DefinitionScene(PackageKind kind = PackageKind::Editor) noexcept;

    bool Ready() const noexcept {
        return registered && tags.built && Definition() != nullptr;
    }

    template <class T>
    T* Get(ObjectHandle handle) const noexcept {
        return asset_test::Pointer<T>(registry, handle);
    }

    SmartObjectDefinition* Definition() const noexcept {
        return Get<SmartObjectDefinition>(definition);
    }

    // 정의의 하위 객체 T를 만든다.
    template <class T>
    ObjectHandle Sub() noexcept {
        StringBuilder<ObjectNameCapacity> name(env.allocator);
        if (!name.TryAppendFormat("O_{}", ++objectCounter)) {
            return ObjectHandle{};
        }

        return asset_test::Make<T>(registry, TypeIdOf<T>(), definition, name.View());
    }

    // owner의 참조 목록에 item을 더한다(빈 handle도 넣는다).
    template <class Owner, class Item>
    bool Add(ObjectHandle owner, ObjectRefArray<Item> Owner::* field, ObjectHandle item) noexcept {
        return asset_test::WithBorrow<Owner>(registry, owner, [&](Owner& data) noexcept {
            return registry.AddReference(access, owner, data.*field, item).IsOk();
        });
    }

    // 조건 식 field에 item을 더한다.
    template <class Owner>
    bool Add(ObjectHandle owner, WorldConditionQuery Owner::* field, ObjectHandle item) noexcept {
        return asset_test::WithBorrow<Owner>(registry, owner, [&](Owner& data) noexcept {
            return registry.AddReference(access, owner, (data.*field).conditions, item).IsOk();
        });
    }

    // 정의에 기본 조건 스키마를 붙인다.
    bool AddSchema() noexcept;

    // id가 number인 자리를 만들어 정의 끝에 붙인다.
    ObjectHandle Slot(uint64 number) noexcept;

    // marker를 가진 행동 T를 만든다.
    template <class T>
    ObjectHandle Behavior(int32 marker) noexcept {
        const ObjectHandle made = Sub<T>();
        if (T* const behavior = Get<T>(made)) {
            behavior->marker = marker;
        }

        return made;
    }

    // probe에 이어진 조건을 만든다.
    ObjectHandle Condition(TestConditionProbe& probe) noexcept {
        const ObjectHandle made = Sub<TestWorldCondition>();
        if (TestWorldCondition* const condition = Get<TestWorldCondition>(made)) {
            condition->probe = &probe;
        }

        return made;
    }

    // name 태그 하나를 out에 더한다.
    bool AddTag(tags::TagSet& out, StringView name) noexcept {
        return out.tags.TryPushBack(tags.Tag(name)).IsOk();
    }

    // name 태그를 가진 사용자만 맞는 질의다.
    bool Require(tags::TagQuery& out, StringView name) noexcept {
        const tags::Tag tag = tags.Tag(name);
        return tags::TryMakeTagQuery(tags::TagQueryExpressionType::AllTagsMatch,
                                     Span<const tags::Tag>(&tag, 1), out)
            .IsOk();
    }

    // price와, 비어 있지 않은 자리 handle을 가진 자유 값을 더한다.
    bool AddData(Array<InstancedStruct<>>& out, int32 price) noexcept;

    // 파괴해서 읽지 못하게 한다. 참조는 남는다.
    bool Destroy(ObjectHandle handle) noexcept {
        return registry.Discard(access, handle).IsOk();
    }

    Result<SharedPtr<const SmartObjectTemplate>> Build() noexcept {
        return BuildSmartObjectTemplate(registry, access, definition, tags.dictionary, counting);
    }

    // slot의 자유 값에 기본값인 T를 더한다. 돌려준 주소는 값을 더 더해도 그대로다. 실패하면
    // Fatal이다.
    template <class T>
    T& AddSlotData(ObjectHandle slot) noexcept {
        InstancedStruct<> value;
        SmartObjectSlotDefinition* const target = Get<SmartObjectSlotDefinition>(slot);
        if (target == nullptr || !value.Emplace<T>(env.types, env.allocator) ||
            !target->definitionData.TryPushBack(Move(value))) {
            platform::Fatal("Test slot data could not be added");
        }

        return *target->definitionData[target->definitionData.Size() - 1].Get<T>();
    }

    // 정의의 잘못들이다. 검사 자체가 실패하면 Fatal이다.
    Array<SmartObjectDefinitionIssue> Issues() noexcept;

    asset_test::AssetEnv env;
    SmartObjectTags tags;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    // 실행 사본이 쓰는 allocator다.
    ConditionAllocator counting;
    RootRef<Object> package;
    ObjectHandle definition;
    uint32 objectCounter = 0;
    bool registered = false;
};

// behavior가 시험 행동이면 그 marker이고, 비었으면 0이다.
inline int32 MarkerOf(const SmartObjectRuntimeBehavior* behavior) noexcept {
    return behavior != nullptr ? static_cast<const TestRuntimeBehavior*>(behavior)->marker : 0;
}

} // namespace rocks::smart_object_test
