#include "AbilityFeatureGame.h"

#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Abilities/AbilitiesModule.h>
#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <AbilityFeatures/GameFeatureActionAddAbilities.generated.h>
#include <AbilityFeatures/GameFeatureActionAddAbilities.h>
#include <AbilityFeatures/GameFeatureActionAddAttributeDefaults.generated.h>
#include <AbilityFeatures/GameFeatureActionAddAttributeDefaults.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <stdio.h>

// 능력 action의 데이터 검사다(Docs/Design/Abilities 11.2.2절). 에디터와 쿠킹이 같은 검사를 부른다.
using namespace rocks;

namespace ability_feature_validate_tests_file {

using abilities_fixture::TestPowerSet;
using namespace ability_feature_test;

namespace {

struct KitName {
    uint64 asset = 0;
    StringView path{};
};

struct EntryText {
    TypeId actorClass{};
    std::initializer_list<KitName> kits{};
};

// 검사 결과가 expected인지다. 비면 문제가 없어야 한다.
bool Same(Result<void> valid, StringView problem, StringView expected) noexcept {
    const bool same =
        problem == expected &&
        (expected.IsEmpty() ? valid.IsOk() : !valid && valid.Error() == ErrorCode::InvalidArgument);
    if (!same) {
        printf("  %.*s\n", static_cast<int>(problem.ByteCount()), problem.Data());
    }

    return same;
}

bool Says(std::initializer_list<EntryText> entries, StringView expected) noexcept {
    asset_test::AssetEnv env;
    Allocator& allocator = env.allocator;
    GameFeatureActionAddAbilities action(allocator);
    for (const EntryText& entry : entries) {
        GameFeatureAbilityEntry made(allocator);
        made.actorClass = ClassRef<Actor>(entry.actorClass);
        for (const KitName& kit : entry.kits) {
            SoftObjectRef<AbilityKit> ref(allocator);
            CHECK(kit.asset == 0 || ref.TryAssign(asset_test::FixedId(kit.asset), kit.path));
            CHECK(made.kits.TryPushBack(Move(ref)));
        }

        CHECK(action.abilities.TryPushBack(Move(made)));
    }

    StringBuilder<256> problem(allocator);
    Result<void> valid = action.Validate(*env.target, problem);
    return Same(Move(valid), problem.View(), expected);
}

// TestPowerSet의 strength를 value로 정하는 항목 count개다.
bool DefaultsSay(uint32 count, StringView attribute, StringView expected) noexcept {
    asset_test::AssetEnv env;
    Allocator& allocator = env.allocator;
    CHECK(RegisterAbilitiesTypes(env.modules));
    CHECK(generated::AbilitiesTestFixtures::RegisterModuleTypes(env.modules));
    GameFeatureActionAddAttributeDefaults action(allocator);
    const auto name = env.names.TryIntern(attribute);
    if (!name) {
        return false;
    }

    for (uint32 index = 0; index < count; ++index) {
        AttributeSetEntry entry(allocator);
        entry.set = ClassRef<AttributeSet>(TypeIdOf<TestPowerSet>());
        CHECK(entry.initial.TryPushBack(AttributeInitial{name.Value(), 1.0f}));
        CHECK(action.defaults.TryPushBack(Move(entry)));
    }

    StringBuilder<256> problem(allocator);
    Result<void> valid = action.Validate(*env.target, problem);
    return Same(Move(valid), problem.View(), expected);
}

} // namespace

TEST(AbilityFeatureValidate_Abilities) {
    const TypeId hero = ObjectTypeIdOf<HeroActor>();
    CHECK(Says({}, ""));
    CHECK(Says({{hero, {{1}, {2}}}, {hero, {{1}}}}, ""));
    CHECK(Says({{{}, {{1}}}}, "ability entry 0 has no actor class"));
    CHECK(Says({{hero, {{1}}}, {ObjectTypeIdOf<Actor>(), {{1}}}},
               "ability entry 1 names Actor itself; choose a derived class"));
    CHECK(Says({{hero, {}}}, "ability entry 0 has no ability kits"));
    CHECK(Says({{hero, {{1}, {0}}}}, "ability entry 0: kit 1 is not set"));
    CHECK(Says({{hero, {{1, "Inner"}}}},
               "ability entry 0: kit 0 names an object inside an asset; choose an ability kit "
               "asset"));
    CHECK(Says({{hero, {{1}, {2}, {1}}}}, "ability entry 0: kits 0 and 2 are the same asset"));
}

// 나머지 문제는 CheckAttributeDefaults의 시험이 본다.
TEST(AbilityFeatureValidate_AttributeDefaults) {
    CHECK(DefaultsSay(0, "strength", ""));
    CHECK(DefaultsSay(1, "strength", ""));
    CHECK(DefaultsSay(2, "strength", "attribute defaults entries 0 and 1 name the same class"));
    CHECK(DefaultsSay(1, "wisdom",
                      "attribute defaults entry 0: TestPowerSet has no attribute 'wisdom'"));
}

} // namespace ability_feature_validate_tests_file
