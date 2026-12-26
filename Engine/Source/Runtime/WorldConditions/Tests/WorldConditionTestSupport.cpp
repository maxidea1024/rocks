#include "WorldConditionTestSupport.h"

#include <WorldConditions/WorldConditionsModule.h>
#include <WorldConditionsTestFixtures/WorldConditionsTestFixtures.module.generated.h>

// ConditionScene의 생성자다. 모듈 생성 헤더는 번역 단위만 include한다
// (Docs/Design/ReflectionGeneratedSources.ko.md 8절).
namespace rocks::world_condition_test {

using world_condition_fixture::TestConditionOwner;
using world_condition_fixture::TestConditionSchema;

ConditionScene::ConditionScene() noexcept
    : registry(*env.source), access(registry.OwnerAccess()), counting(env.allocator),
      probes(env.allocator) {
    if (!env.Ready() || !probes.TryReserve(MaxProbes) ||
        !RegisterWorldConditionsTypes(env.modules) ||
        !generated::WorldConditionsTestFixtures::RegisterModuleTypes(env.modules)) {
        return;
    }

    auto madePackage =
        NewPackage(registry, access, asset_test::FixedId(PackageId), PackageKind::Editor);
    if (!madePackage) {
        return;
    }

    package = Move(madePackage.Value());
    auto madeSchema = registry.NewObject<Object>(access, TypeIdOf<TestConditionSchema>(),
                                                 package.Handle(), "Schema");
    auto madeOwner = registry.NewObject<Object>(access, TypeIdOf<TestConditionOwner>(),
                                                package.Handle(), "Owner");
    if (!madeSchema || !madeOwner) {
        return;
    }

    schema = Move(madeSchema.Value());
    owner = Move(madeOwner.Value());
    registered = true;
}

bool ConditionScene::Clear() noexcept {
    return asset_test::WithBorrow<TestConditionOwner>(
        registry, owner.Handle(), [&](TestConditionOwner& data) noexcept {
            return registry.ClearReferences(access, owner.Handle(), data.query.conditions).IsOk();
        });
}

} // namespace rocks::world_condition_test
