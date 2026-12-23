#include "WorldConditionTestSupport.h"

#include <WorldConditionsTestFixtures/TestConditionUser.generated.h>
#include <WorldConditionsTestFixtures/TestConditionUser.h>
#include <WorldConditionsTestFixtures/TestDataCondition.generated.h>
#include <WorldConditionsTestFixtures/TestDataCondition.h>
#include <WorldConditionsTestFixtures/TestMood.generated.h>
#include <WorldConditionsTestFixtures/TestMood.h>
#include <WorldConditionsTestFixtures/TestRefusedCondition.generated.h>
#include <WorldConditionsTestFixtures/TestRefusedCondition.h>

// 조건 식 만들기와 문맥 layout이다(Docs/Design/SmartObject 2.2·2.3절).
namespace rocks::test {

namespace world_condition_build_tests_file {

namespace {

using namespace world_condition_fixture;
using world_condition_test::ConditionLogs;
using world_condition_test::ConditionScene;

} // namespace

TEST(WorldConditionBuild_EmptyExpression) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    auto made = scene.Build(layout.Value());
    REQUIRE(made.IsOk());
    CHECK(made.Value()->IsEmpty());
    CHECK(made.Value()->StateBlockSize() == 0);
    CHECK(logs.Total() == 0);
}

TEST(WorldConditionBuild_ReportsEveryBadCondition) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    // 첫 오류만 코드가 다르다.
    TestWorldCondition* const failing = scene.Add();
    REQUIRE(scene.AddReference(ObjectHandle{}));
    REQUIRE(scene.AddCondition<TestRefusedCondition>(nullptr) != nullptr);
    TestWorldCondition* const deep = scene.Add();
    TestWorldCondition* const null = scene.Add();
    REQUIRE(deep != nullptr && failing != nullptr && null != nullptr);
    deep->expressionDepth = WorldConditionMaxDepth + 1;
    failing->failCreate = true;
    null->returnNull = true;
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    const auto made = scene.Build(layout.Value());
    REQUIRE(!made.IsOk());
    CHECK(made.Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, "World conditions (Test): condition 1 is empty") == 1);
    CHECK(logs.Count(LogLevel::Error, "condition 2 (") == 1);
    CHECK(logs.Count(LogLevel::Error, "is not allowed by the schema") == 1);
    CHECK(logs.Count(LogLevel::Error, "expression depth 5, but 4 is the deepest") == 1);
    CHECK(logs.Count(LogLevel::Error, "can't be created: Unsupported") == 1);
    CHECK(logs.Count(LogLevel::Error, "can't be created: InvalidArgument") == 1);
    CHECK(logs.Total() == 5);
}

TEST(WorldConditionBuild_FirstDepthIsIgnored) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestWorldCondition* const first = scene.Add();
    TestWorldCondition* const second = scene.Add();
    REQUIRE(first != nullptr && second != nullptr);
    first->expressionDepth = WorldConditionMaxDepth + 1;
    second->expressionDepth = WorldConditionMaxDepth;
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    const auto made = scene.Build(layout.Value());
    REQUIRE(made.IsOk());
    REQUIRE(made.Value()->Items().Size() == 2);
    CHECK(made.Value()->Items()[0].nextDepth == WorldConditionMaxDepth);
    CHECK(made.Value()->Items()[1].nextDepth == 0);
    CHECK(logs.Total() == 0);
}

TEST(WorldConditionBuild_ConditionCountLimit) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestConditionProbe probe(scene.env.allocator);
    for (usize index = 0; index < WorldConditionMaxConditions; ++index) {
        REQUIRE(scene.AddCondition<TestWorldCondition>(&probe) != nullptr);
    }

    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    CHECK(scene.Build(layout.Value()).IsOk());
    CHECK(logs.Total() == 0);
    REQUIRE(scene.AddCondition<TestWorldCondition>(&probe) != nullptr);
    const auto over = scene.Build(layout.Value());
    REQUIRE(!over.IsOk());
    CHECK(over.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, "has more than 255 conditions") == 1);
}

TEST(WorldConditionBuild_PlacesAlignedStates) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestWorldCondition* const small = scene.Add();
    TestWorldCondition* const plain = scene.Add();
    TestWorldCondition* const wide = scene.Add();
    TestWorldCondition* const last = scene.Add();
    REQUIRE(small != nullptr && plain != nullptr && wide != nullptr && last != nullptr);
    small->hasSmallState = true;
    wide->hasState = true;
    last->hasSmallState = true;
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    const auto made = scene.Build(layout.Value());
    REQUIRE(made.IsOk());
    const auto items = made.Value()->Items();
    // 4바이트 뒤의 정렬 32 상태는 32로 올린다.
    CHECK(items[0].stateOffset == 0);
    CHECK(items[2].stateOffset == 32);
    CHECK(items[3].stateOffset == 64);
    CHECK(made.Value()->StateBlockSize() == 68);
    CHECK(made.Value()->StateBlockAlignment() == 32);
}

TEST(WorldConditionBuild_ReportsUnreadableCondition) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Add() != nullptr && scene.Add() != nullptr && scene.Add() != nullptr);
    const ObjectHandle condition = scene.Owner()->query.conditions.View()[1];
    REQUIRE(scene.registry.RequestDestroy(scene.access, condition).IsOk());
    WorldCondition* const last = asset_test::Pointer<WorldCondition>(
        scene.registry, scene.Owner()->query.conditions.View()[2]);
    REQUIRE(last != nullptr);
    last->expressionDepth = WorldConditionMaxDepth + 1;
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    CHECK(!scene.Build(layout.Value()).IsOk());
    CHECK(logs.Count(LogLevel::Error, "condition 1 can't be read: ") == 1);
    // 읽지 못한 조건 뒤의 잘못도 알린다.
    CHECK(logs.Count(LogLevel::Error, "condition 2 ") == 1);
    CHECK(logs.Total() == 2);
}

TEST(WorldConditionBuild_RequiredDataMissing) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    // 이름은 있지만 형식이 다르다.
    const WorldConditionDataDesc descs[] = {
        {"Mood", TypeIdOf<TestConditionUser>(), WorldConditionContextType::Dynamic}};
    scene.Schema()->descs = Span<const WorldConditionDataDesc>(descs);
    TestConditionProbe probe(scene.env.allocator);
    REQUIRE(scene.AddCondition<TestDataCondition>(&probe) != nullptr);
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    const auto made = scene.Build(layout.Value());
    REQUIRE(!made.IsOk());
    CHECK(made.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, "needs the context data (Mood)") == 1);
    CHECK(logs.Count(LogLevel::Error, "can't be created: NotFound") == 1);
}

TEST(WorldConditionLayout_RejectsBadDescriptions) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    const auto failure = [&](Span<const WorldConditionDataDesc> descs) noexcept {
        scene.Schema()->descs = descs;
        const auto made = scene.MakeLayout();
        return made.IsOk() ? ErrorCode::None : made.Error();
    };

    const TypeId mood = TypeIdOf<TestMood>();
    const WorldConditionDataDesc unnamed[] = {{"", mood, WorldConditionContextType::Dynamic}};
    CHECK(failure(Span<const WorldConditionDataDesc>(unnamed)) == ErrorCode::InvalidArgument);
    const WorldConditionDataDesc twice[] = {{"Mood", mood, WorldConditionContextType::Dynamic},
                                            {"Mood", mood, WorldConditionContextType::Persistent}};
    CHECK(failure(Span<const WorldConditionDataDesc>(twice)) == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "is empty or used twice") == 2);
    const WorldConditionDataDesc unknown[] = {
        {"Mood", TypeId{1, 2}, WorldConditionContextType::Dynamic}};
    CHECK(failure(Span<const WorldConditionDataDesc>(unknown)) == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "is not a registered class or struct") == 1);
    WorldConditionDataDesc many[WorldConditionMaxContextData + 1];
    CHECK(failure(Span<const WorldConditionDataDesc>(many)) == ErrorCode::CapacityExceeded);
    CHECK(logs.Total() == 4);
    CHECK(scene.counting.live == 0);
}

TEST(WorldConditionBuild_AllocationFailures) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestWorldCondition* const first = scene.Add();
    REQUIRE(first != nullptr && scene.Add() != nullptr);
    first->hasState = true;
    const TypeId mood = TypeIdOf<TestMood>();
    const WorldConditionDataDesc descs[] = {{"Mood", mood, WorldConditionContextType::Dynamic}};
    scene.Schema()->descs = Span<const WorldConditionDataDesc>(descs);
    constexpr uint64 AttemptLimit = 64;
    bool finished = false;
    for (uint64 attempt = 1; attempt < AttemptLimit && !finished; ++attempt) {
        // 한 번만 실패해도 그 오류가 나온다: 이어서 만들지 않고, 데이터 오류로 알리지 않는다.
        scene.counting.FailOnlyAt(attempt);
        const auto run = [&]() noexcept {
            auto layout = scene.MakeLayout();
            if (!layout) {
                return layout.Error();
            }

            auto made = scene.Build(layout.Value());
            if (!made) {
                return made.Error();
            }

            WorldConditionState state(scene.counting);
            const auto initialized = state.Initialize(Move(made.Value()));
            // 실패한 초기화는 상태를 남기지 않는다.
            CHECK(state.IsInitialized() == initialized.IsOk());
            return initialized ? ErrorCode::None : initialized.Error();
        };

        const ErrorCode error = run();
        CHECK(error == ErrorCode::None || error == ErrorCode::OutOfMemory);
        finished = error == ErrorCode::None;
        CHECK(scene.counting.live == 0);
    }

    CHECK(finished);
    CHECK(logs.Total() == 0);
    // 적어도 layout·template·조건 둘·상태에서 실패해 봤다.
    CHECK(scene.counting.attempts > 5);
}

} // namespace world_condition_build_tests_file

} // namespace rocks::test
