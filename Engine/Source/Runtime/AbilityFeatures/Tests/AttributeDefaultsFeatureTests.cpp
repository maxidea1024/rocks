#include "../../Abilities/Tests/AbilityTestSupport.h"
#include "AbilityFeatureGame.h"

#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <AbilityFeatures/GameFeatureActionAddAttributeDefaults.generated.h>
#include <AbilityFeatures/GameFeatureActionAddAttributeDefaults.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

// 수치의 처음 값을 바꾸는 action의 시험이다(Docs/Design/Abilities 11.2.2절). 값을 고르는 순서는
// AttributeDefaultsTests가 본다.
using namespace rocks;

namespace attribute_defaults_feature_tests_file {

using abilities_fixture::TestPowerSet;
using namespace ability_feature_test;
using Game = AbilityFeatureGame;

namespace {

constexpr float ClassStrength = 10.0f;
constexpr float FeatureStrength = 40.0f;

// 켜진 동안 TestPowerSet의 힘이 FeatureStrength에서 시작하는 기능이다.
bool AddDefaults(Game& game, StringView feature, StringView attribute = "strength") noexcept {
    using Action = GameFeatureActionAddAttributeDefaults;
    if (game.Add(feature, "", "") == nullptr) {
        return false;
    }

    Allocator& allocator = game.disk.env.allocator;
    const auto name = game.disk.env.names.TryIntern(attribute);
    return name && game.AddAction<Action>(feature, "Defaults", [&](Action& action) noexcept {
        AttributeSetEntry entry(allocator);
        entry.set = ClassRef<AttributeSet>(TypeIdOf<TestPowerSet>());
        return entry.initial.TryPushBack(AttributeInitial{name.Value(), FeatureStrength}) &&
               action.defaults.TryPushBack(Move(entry));
    });
}

// TestPowerSet을 가진 새 Actor다.
ObjectHandle SpawnStrong(Game& game) noexcept {
    const ObjectHandle rock = game.Spawn<RockActor>();
    const ability_test::SetSpec set{TypeIdOf<TestPowerSet>(), {}};
    (void)ability_test::AddAbilities(game.Current(), rock,
                                     Span<const ability_test::SetSpec>(&set, 1));
    CHECK(game.Settle());
    return rock;
}

} // namespace

// 켜진 동안 붙는 묶음만 듣는다. 켤 때도 끌 때도 이미 붙은 것은 그대로다.
TEST(AttributeDefaultsFeature_ChangesNewSets) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("defaultsfollow");
    REQUIRE(AddDefaults(game, "Fish") && game.Start({.play = true}));
    const ObjectHandle before = SpawnStrong(game);
    REQUIRE(game.Strength(before) == ClassStrength);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(game.Reach("Fish", State::Active));
        const ObjectHandle during = SpawnStrong(game);
        CHECK(game.Strength(during) == FeatureStrength && game.Strength(before) == ClassStrength);
        REQUIRE(game.Reach("Fish", State::Loaded));
        CHECK(game.Strength(during) == FeatureStrength);
        CHECK(game.Strength(SpawnStrong(game)) == ClassStrength);
    }

    // 새 맵에도 등록한다.
    REQUIRE(game.Reach("Fish", State::Active) && game.OpenNext());
    CHECK(game.Strength(SpawnStrong(game)) == FeatureStrength);
    CHECK(logs.IsQuiet());
}

// 능력을 주는 action과 달리 클라이언트에서도 듣는다.
TEST(AttributeDefaultsFeature_WorksOnClients) {
    Game game("defaultsclient");
    REQUIRE(AddDefaults(game, "Fish"));
    game.game.netMode = NetMode::Client;
    REQUIRE(game.Start({.play = true}) && game.BeginReplicatedPlay());
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.Strength(SpawnStrong(game)) == FeatureStrength);
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.Strength(SpawnStrong(game)) == ClassStrength);
}

// 쿠킹의 검사를 거치지 않은 잘못된 데이터는 기능이 올라올 때 걸린다. 까닭을 남기고 아무것도 바꾸지
// 않는다.
TEST(AttributeDefaultsFeature_ReportsWrongData) {
    GameFeatureLogs logs("AbilityFeatures");
    Game game("defaultswrong");
    REQUIRE(AddDefaults(game, "Fish", "wisdom") && game.Start({.play = true}));
    REQUIRE(game.Go("Fish", State::Active) == ErrorCode::None && game.Settle());
    CHECK(game.Strength(SpawnStrong(game)) == ClassStrength);
    logs.Pump();
    CHECK(!game.IsAt("Fish", State::Active));
    CHECK(logs.text.Count("Error: Fish could not become Registered") == 1);
    CHECK(logs.text.Count("TestPowerSet has no attribute 'wisdom'") == 1);
}

} // namespace attribute_defaults_feature_tests_file
