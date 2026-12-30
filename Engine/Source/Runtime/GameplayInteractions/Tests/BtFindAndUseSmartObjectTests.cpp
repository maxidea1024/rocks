#include "InteractionAgentTestSupport.h"
#include "InteractionQueryTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayStateTree/Tests/BtRunStateTreeTestSupport.h>

#include <AiTestFixtures/TestEqsGenerator.generated.h>
#include <AiTestFixtures/TestEqsGenerator.h>
#include <GameplayInteractions/BehaviorTree/BtTaskFindAndUseSmartObject.generated.h>
#include <GameplayInteractions/BehaviorTree/BtTaskFindAndUseSmartObject.h>
#include <GameplayInteractions/Eqs/EnvQueryGeneratorSmartObjects.generated.h>
#include <GameplayInteractions/Eqs/EnvQueryGeneratorSmartObjects.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.generated.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.h>
#include <Tags/TagQueryBuilder.h>

// 자리를 찾아서 쓰는 behavior tree task의 시험이다(Docs/Design/SmartObject 6.4절).
namespace rocks::test {

namespace bt_find_and_use_tests_file {

namespace {

using namespace interaction_test;
using Priority = SmartObjectClaimPriority;
using Slots = SmartObjectSlotState;

constexpr const char* WaitsWarning =
    "Behavior tree ({Asset}) task ({Node}) always waits until the smart object is used; Wait For "
    "Gameplay Task is ignored";
constexpr const char* ItemsError =
    "Behavior tree ({Asset}) task ({Node}) can't use the {Item} items of its EQS query: {Error}";
constexpr const char* TagQueryError =
    "Behavior tree ({Asset}) task ({Node}) has a broken activity tag query";
constexpr const char* NeedsWarning = "Behavior tree ({Asset}) task ({Node}) needs {Missing}";
constexpr uint64 QueryId = 0x6300;
constexpr float SmallRadius = 100.0f;

// Select(selector) [Main(sequence) [Use, Next], Other]다. 자리를 쓰는 데 성공하면 Next, 실패하면
// Other에서 기다린다.
struct FindScene : AgentScene {
    FindScene() noexcept : behavior(tree, BehaviorId) {
        const ObjectHandle select = behavior.Add<BtSelector>({}, "Select");
        const ObjectHandle main = behavior.Add<BtSequence>(select, "Main");
        use = behavior.Add<BtTaskFindAndUseSmartObject>(main, "Use");
        ready = ready && !use.IsNull() && !behavior.AddProbe(main, "Next").IsNull() &&
                !behavior.AddProbe(select, "Other").IsNull();
    }

    ~FindScene() {
        // World는 behavior의 기록보다 나중에 없어진다.
        if (!brain.IsNull()) {
            Stop();
        }
    }

    BtTaskFindAndUseSmartObject& Use() noexcept {
        return *tree.Get<BtTaskFindAndUseSmartObject>(use);
    }

    // controller에서 behavior tree를 돌린다.
    bool RunTree(ObjectHandle controller) noexcept {
        const auto made = behavior.Build();
        if (!made || !RunBehaviorTree(world.Current(), controller, made.Value())) {
            return false;
        }

        const auto found = world.Current().With<AiController>(
            controller, [](AiController& value) noexcept { return value.Brain(); });
        brain = found ? found.Value() : ObjectHandle{};
        return !brain.IsNull();
    }

    void Stop() noexcept {
        static_cast<void>(world.Current().With<BehaviorTreeComponent>(
            brain, [](BehaviorTreeComponent& value) noexcept { value.StopTree(); }));
    }

    bool IsAt(StringView name) noexcept {
        return NodeStatus(world.Current(), brain, name) == BtTaskStatus::Active;
    }

    // 활성 task가 name이 될 때까지 돌린다.
    bool Reaches(StringView name) noexcept {
        return world.RunUntil([&]() noexcept { return IsAt(name); }, MoveFrameLimit);
    }

    bool Uses(uint32 times = 1) noexcept {
        return world.RunUntil(
            [&]() noexcept { return tree.log.Count("T", TestCall::EnterState) == times; },
            MoveFrameLimit);
    }

    // query를 Use에 건다.
    bool Ask(ObjectHandle query) noexcept {
        ObjectRegistry& registry = tree.scene.registry;
        return !query.IsNull() &&
               asset_test::WithBorrow<BtTaskFindAndUseSmartObject>(
                   registry, use, [&](BtTaskFindAndUseSmartObject& value) noexcept {
                       return registry
                           .SetReference(tree.scene.access, use, value.eqsRequest.queryTemplate,
                                         query)
                           .IsOk();
                   });
    }

    // 점 하나를 내는 질의를 Use에 건다.
    bool UsePointQuery() noexcept {
        const InteractionQuery<ai_fixture::TestEqsGenerator> query(tree, QueryId);
        return query.generator != nullptr && query.generator->points.TryPushBack(SlotPlace) &&
               Ask(query.asset);
    }

    // 둘레의 자리를 내는 질의를 Use에 건다.
    bool UseSlotQuery() noexcept {
        const InteractionQuery<EnvQueryGeneratorSmartObjects> query(tree, QueryId);
        return Ask(query.asset);
    }

    BehaviorAsset behavior;
    ObjectHandle use;
    ObjectHandle brain;
};

// 활동 태그 name을 모두 바라는 질의를 Use에 넣는다.
bool Requires(FindScene& scene, StringView name) noexcept {
    const tags::Tag tag = scene.Tag(name);
    return tags::TryMakeTagQuery(tags::TagQueryExpressionType::AllTagsMatch,
                                 Span<const tags::Tag>(&tag, 1), scene.Use().activityRequirements)
        .IsOk();
}

} // namespace

// tree의 결과가 노드의 결과다. 다음 노드를 시작할 때 자리는 이미 비었다.
TEST(BtFindAndUseSmartObject_UsesTheSlotAround) {
    for (const bool succeeds : {true, false}) {
        FindScene scene;
        REQUIRE(scene.OpenWithAgent() && scene.RunTree(scene.agent.ai));
        REQUIRE(scene.Uses());
        CHECK(scene.IsAt("Use") && scene.IsAgentAt(EntrancePlace));
        CHECK(scene.StateOf(scene.Slot()) == Slots::Occupied);
        scene.hook.FinishWith(succeeds ? StateTreeFinishTaskType::Succeeded
                                       : StateTreeFinishTaskType::Failed);
        CHECK(scene.Reaches(succeeds ? "Next" : "Other"));
        CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
    }
}

TEST(BtFindAndUseSmartObject_FailsWithoutAUsableSlot) {
    enum class Lack : uint8 {
        TooFar,
        NoInteraction,
        OtherActivity,
        Taken
    };

    for (const Lack lack : {Lack::TooFar, Lack::NoInteraction, Lack::OtherActivity, Lack::Taken}) {
        FindScene scene;
        REQUIRE(scene.ready);
        SmartObjectSlotDefinition& seat = scene.AddSeat();
        REQUIRE(seat.activityTags.tags.TryPushBack(scene.Tag("Activity.Sit")));
        if (lack == Lack::TooFar) {
            scene.Use().radius = SmallRadius;
        } else if (lack == Lack::NoInteraction) {
            scene.definition.AddBehavior<smart_object_fixture::TestOtherBehavior>();
        } else if (lack == Lack::OtherActivity) {
            REQUIRE(Requires(scene, "Activity.Sleep"));
        }

        REQUIRE(scene.OpenWithAgent());
        const auto held =
            lack == Lack::Taken ? scene.Claim(scene.Slot()) : SmartObjectClaimHandle{};
        REQUIRE(scene.RunTree(scene.agent.ai));
        CHECK(scene.Reaches("Other") && scene.tree.log.Size() == 0);
        CHECK(scene.Objects().IsClaimValid(held) == (lack == Lack::Taken));
        CHECK(scene.StateOf(scene.Slot()) == (lack == Lack::Taken ? Slots::Claimed : Slots::Free));
    }
}

// 활동이 맞는 자리를 고르고, 우선순위가 낮은 예약은 빼앗는다.
TEST(BtFindAndUseSmartObject_TakesALowerClaimOfTheActivity) {
    FindScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddSeat().activityTags.tags.TryPushBack(scene.Tag("Activity.Sleep")));
    REQUIRE(scene.AddSeat().activityTags.tags.TryPushBack(scene.Tag("Activity.Sit.Bench")));
    REQUIRE(Requires(scene, "Activity.Sit") && scene.OpenWithAgent());
    const SmartObjectClaimHandle low = scene.Claim(scene.Slot(1), Priority::Low);
    REQUIRE(low.IsSet() && scene.RunTree(scene.agent.ai) && scene.Uses());
    CHECK(!scene.Objects().IsClaimValid(low));
    CHECK(scene.StateOf(scene.Slot(0)) == Slots::Free);
    CHECK(scene.StateOf(scene.Slot(1)) == Slots::Occupied);
}

// 트리를 멈추면 걷기나 tree를 멈추고 자리를 비운다.
TEST(BtFindAndUseSmartObject_StopsWithTheBehaviorTree) {
    for (const bool moving : {true, false}) {
        FindScene scene;
        REQUIRE(scene.OpenWithAgent() && scene.RunTree(scene.agent.ai));
        REQUIRE(moving ? scene.world.Frames(MoveStartFrames) : scene.Uses());
        CHECK(scene.StateOf(scene.Slot()) == (moving ? Slots::Claimed : Slots::Occupied));
        scene.Stop();
        CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
        CHECK(scene.tree.log.Count("T", TestCall::ExitState) == (moving ? 0u : 1u));
        CHECK(scene.world.Frames(MoveStartFrames));
        CHECK(AgentStatus(scene.world.Current(), scene.agent) == PathFollowingStatus::Idle);
        CHECK(!scene.IsAt("Next") && !scene.IsAt("Other"));
    }
}

// 기다리지 않게 정해도 자리를 다 쓸 때까지 기다린다.
TEST(BtFindAndUseSmartObject_AlwaysWaits) {
    FindScene scene;
    REQUIRE(scene.ready);
    scene.Use().waitForGameplayTask.defaultValue = false;
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    REQUIRE(scene.OpenWithAgent() && scene.RunTree(scene.agent.ai));
    CHECK(logs.Count(LogLevel::Warning, WaitsWarning) == 1);
    CHECK(scene.Uses() && scene.IsAt("Use"));
    scene.hook.FinishWith(StateTreeFinishTaskType::Succeeded);
    CHECK(scene.Reaches("Next"));
}

TEST(BtFindAndUseSmartObject_NeedsAPawn) {
    FindScene scene;
    REQUIRE(scene.OpenWithAgent());
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    REQUIRE(scene.RunTree(scene.world.Spawn<AiController>()));
    CHECK(scene.Reaches("Other") && logs.Count(LogLevel::Warning, NeedsWarning) >= 1);
}

TEST(BtFindAndUseSmartObject_DescribesTheSearch) {
    FindScene around;
    REQUIRE(around.ready);
    const auto byRadius = around.behavior.Build();
    REQUIRE(byRadius);
    CHECK(test::ai_bt_run::bt_move_test::DescriptionIs(
        *byRadius.Value(), "Use", "BtTaskFindAndUseSmartObject: radius 500 cm"));

    FindScene queried;
    REQUIRE(queried.ready && queried.UsePointQuery());
    const auto byQuery = queried.behavior.Build();
    REQUIRE(byQuery);
    const BtRuntimeNode* const node =
        test::ai_bt_run::FindRuntimeNode(*byQuery.Value()->Template(0), "Use");
    String text(queried.world.allocator);
    REQUIRE(node != nullptr && node->StaticDescription(text));
    CHECK(text.View().Contains(": EQS query "));
}

TEST(BtFindAndUseSmartObject_BrokenActivityQueryDoesNotBuild) {
    FindScene scene;
    // 식이 없는데 태그가 있다.
    REQUIRE(scene.ready &&
            scene.Use().activityRequirements.tags.TryPushBack(scene.Tag("Activity.Sit")));
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(!scene.behavior.Build());
    CHECK(logs.Count(LogLevel::Error, TagQueryError) == 1);
}

// Smart Object item이 아닌 질의의 결과는 쓰지 못한다.
TEST(BtFindAndUseSmartObject_RefusesOtherQueryItems) {
    FindScene scene;
    REQUIRE(scene.ready && scene.UsePointQuery() && scene.OpenWithAgent());
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    REQUIRE(scene.RunTree(scene.agent.ai));
    CHECK(scene.Reaches("Other") && logs.Count(LogLevel::Error, ItemsError) >= 1);
    CHECK(scene.StateOf(scene.Slot()) == Slots::Free && scene.tree.log.Size() == 0);
}

// 질의가 고른 자리를 쓴다. 활동은 질의가 거르므로 노드의 것은 보지 않는다.
TEST(BtFindAndUseSmartObject_UsesTheSlotOfTheQuery) {
    for (const bool succeeds : {true, false}) {
        FindScene scene;
        REQUIRE(scene.ready && scene.UseSlotQuery() && Requires(scene, "Activity.Sleep"));
        REQUIRE(scene.OpenWithAgent() && scene.RunTree(scene.agent.ai) && scene.Uses());
        CHECK(scene.IsAt("Use") && scene.IsAgentAt(EntrancePlace));
        CHECK(scene.StateOf(scene.Slot()) == Slots::Occupied);
        scene.hook.FinishWith(succeeds ? StateTreeFinishTaskType::Succeeded
                                       : StateTreeFinishTaskType::Failed);
        CHECK(scene.Reaches(succeeds ? "Next" : "Other"));
        CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
    }
}

// 다른 행동만 있는 자리는 질의가 내도 쓰지 않는다.
TEST(BtFindAndUseSmartObject_SkipsQueriedSlotsWithoutAnInteraction) {
    FindScene scene;
    REQUIRE(scene.ready && scene.UseSlotQuery());
    scene.definition.AddBehavior<smart_object_fixture::TestOtherBehavior>();
    REQUIRE(scene.OpenWithAgent() && scene.RunTree(scene.agent.ai));
    CHECK(scene.Reaches("Other") && scene.StateOf(scene.Slot()) == Slots::Free);
}

// 질의가 끝난 자리에서 바로 시작한 tree가 behavior tree를 멈춰도 된다.
TEST(BtFindAndUseSmartObject_StopsWhileStartingAfterTheQuery) {
    FindScene scene;
    REQUIRE(scene.ready && scene.UseSlotQuery());
    scene.Use().moveTo = SmartObjectMoveTarget::None;
    REQUIRE(scene.OpenWithAgent());
    scene.hook.Once(TestCall::EnterState,
                    [&scene](StateTreeExecutionContext&, const StateTreeRuntimeNode&) noexcept {
                        scene.Stop();
                    });
    REQUIRE(scene.RunTree(scene.agent.ai) && scene.Uses());
    CHECK(scene.world.Frames(MoveStartFrames));
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
    CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
    CHECK(!scene.IsAt("Next") && !scene.IsAt("Other"));
}

// 기다리던 질의는 트리를 멈추면 버린다.
TEST(BtFindAndUseSmartObject_StopDropsTheQuery) {
    FindScene scene;
    REQUIRE(scene.ready && scene.UsePointQuery() && scene.OpenWithAgent());
    EnvQueryManager& queries = *scene.world.Current().GetSubsystem<EnvQueryManager>();
    const EnvQueryManagerConfig usual = queries.Config();
    // 쓸 시간이 없으면 질의는 한 단계도 나아가지 않는다.
    EnvQueryManagerConfig held = usual;
    held.maxAllowedTestingTime = 0.0;
    queries.Configure(held);
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    REQUIRE(scene.RunTree(scene.agent.ai));
    CHECK(scene.Reaches("Use") && scene.world.Frames(MoveStartFrames) && scene.IsAt("Use"));
    scene.Stop();
    queries.Configure(usual);
    CHECK(scene.world.Frames(MoveStartFrames) && !scene.IsAt("Other"));
    CHECK(logs.Count(LogLevel::Error, ItemsError) == 0);
}

// 자리를 쓰는 동안 무엇이 없어져도 자리가 남지 않는다.
TEST(BtFindAndUseSmartObject_EndsWithWhatItUses) {
    enum class Gone : uint8 {
        Object,
        Pawn
    };

    for (const Gone gone : {Gone::Object, Gone::Pawn}) {
        for (const bool moving : {true, false}) {
            FindScene scene;
            REQUIRE(scene.OpenWithAgent() && scene.RunTree(scene.agent.ai));
            REQUIRE(moving ? scene.world.Frames(MoveStartFrames) : scene.Uses());
            const ObjectHandle actor = gone == Gone::Object ? scene.actor : scene.agent.pawn;
            REQUIRE(scene.world.Current().DestroyActor(actor));
            CHECK(scene.world.Frames(MoveStartFrames) && !scene.IsAt("Next"));
            CHECK(gone == Gone::Pawn || scene.IsAt("Other"));
            CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
            CHECK(scene.tree.log.Count("T", TestCall::ExitState) == (moving ? 0u : 1u));
        }
    }
}

// tree의 콜백 안에서 behavior tree를 멈춰도 갱신이 끝난 뒤 한 번 나간다.
TEST(BtFindAndUseSmartObject_StopsFromInsideTheTree) {
    for (const TestCall call : {TestCall::EnterState, TestCall::Tick}) {
        FindScene scene;
        REQUIRE(scene.OpenWithAgent());
        bool early = false;
        scene.hook.Once(call, [&scene, &early](StateTreeExecutionContext&,
                                               const StateTreeRuntimeNode&) noexcept {
            scene.Stop();
            early = scene.tree.log.Count("T", TestCall::ExitState) != 0;
        });
        REQUIRE(scene.RunTree(scene.agent.ai) && scene.Uses());
        CHECK(scene.world.Frames(MoveStartFrames) && !early && !scene.hook.IsPending());
        CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
        CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
        CHECK(!scene.IsAt("Next") && !scene.IsAt("Other"));
    }
}

} // namespace bt_find_and_use_tests_file

} // namespace rocks::test
