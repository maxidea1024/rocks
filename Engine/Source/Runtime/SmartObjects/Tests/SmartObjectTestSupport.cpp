#include "SmartObjectTestSupport.h"

#include <Navigation/NavigationModule.h>
#include <SmartObjects/SmartObjectsModule.h>
#include <SmartObjectsTestFixtures/SmartObjectsTestFixtures.module.generated.h>
#include <WorldConditionsTestFixtures/WorldConditionsTestFixtures.module.generated.h>

// DefinitionScene의 정의다. 모듈 생성 헤더는 번역 단위만 include한다
// (Docs/Design/ReflectionGeneratedSources.ko.md 8절).
namespace rocks::smart_object_test {

DefinitionScene::DefinitionScene(PackageKind kind) noexcept
    : registry(*env.source), access(registry.OwnerAccess()), counting(env.allocator) {
    if (!env.Ready() || !RegisterSmartObjectsTypes(env.modules) ||
        !RegisterNavigationTypes(env.modules) ||
        !generated::WorldConditionsTestFixtures::RegisterModuleTypes(env.modules) ||
        !generated::SmartObjectsTestFixtures::RegisterModuleTypes(env.modules)) {
        return;
    }

    ConstructionContext transaction(registry, access);
    auto made = NewPackage(transaction, asset_test::FixedId(DefinitionId), kind);
    if (!made) {
        return;
    }

    auto asset =
        NewRepresentativeAsset(transaction, made.Value(), TypeIdOf<SmartObjectDefinition>());
    if (!asset) {
        return;
    }

    auto root = transaction.Commit();
    if (!root) {
        return;
    }

    package = Move(root.Value());
    definition = asset.Value();
    registered = true;
}

bool DefinitionScene::AddSchema() noexcept {
    const ObjectHandle schema = Sub<SmartObjectConditionSchema>();
    return asset_test::WithBorrow<SmartObjectDefinition>(
        registry, definition, [&](SmartObjectDefinition& data) noexcept {
            return registry.SetReference(access, definition, data.conditionSchema, schema).IsOk();
        });
}

ObjectHandle DefinitionScene::Slot(uint64 number) noexcept {
    const ObjectHandle made = Sub<SmartObjectSlotDefinition>();
    SmartObjectSlotDefinition* const slot = Get<SmartObjectSlotDefinition>(made);
    if (slot == nullptr) {
        return ObjectHandle{};
    }

    slot->id = Guid{DefinitionId, number};
    return Add(definition, &SmartObjectDefinition::slots, made) ? made : ObjectHandle{};
}

bool DefinitionScene::AddData(Array<InstancedStruct<>>& out, int32 price) noexcept {
    InstancedStruct<> value;
    if (!value.Emplace<TestSlotData>(env.types, env.allocator)) {
        return false;
    }

    value.Get<TestSlotData>()->price = price;
    value.Get<TestSlotData>()->handle = SmartObjectSlotHandle{SmartObjectHandle{3, 1}, 2};
    return out.TryPushBack(Move(value)).IsOk();
}

Array<SmartObjectDefinitionIssue> DefinitionScene::Issues() noexcept {
    Array<SmartObjectDefinitionIssue> issues(env.allocator);
    if (!ValidateSmartObjectDefinition(registry, access, definition, issues)) {
        platform::Fatal("The test definition could not be checked");
    }

    return issues;
}

} // namespace rocks::smart_object_test
