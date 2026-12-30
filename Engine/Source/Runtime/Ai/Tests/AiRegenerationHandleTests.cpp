#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <TestSupport/Test.h>

// Ai 재생성 native handle 옮기기 시험이다(Docs/Design/EngineRuntime 41장): behavior tree의
// blackboard와 blackboard의 brain이 새 객체로 옮는다(서 있는 트리는 Warning 없음).
namespace rocks::eqs_test::regeneration_file {

namespace {

constexpr const char* ObserversLost =
    "Behavior tree #{Slot} blackboard was regenerated while the tree runs; blackboard observers "
    "were lost (restart the tree)";

struct Pair {
    ObjectHandle from;
    ObjectHandle to;
};

ObjectHandle RemapPair(void* user, ObjectHandle old) noexcept {
    const Pair& pair = *static_cast<const Pair*>(user);
    return old == pair.from ? pair.to : old;
}

// blackboard·behavior tree를 가진 Actor다(등록 때 서로 찾는다).
struct Brain {
    ObjectHandle actor;
    ObjectHandle blackboard;
    ObjectHandle tree;
};

Brain SpawnBrain(World& world) noexcept {
    Brain made;
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return made;
    }

    made.actor = actor.Value();
    auto blackboard = world.AddComponent<BlackboardComponent>(made.actor);
    auto tree = world.AddComponent<BehaviorTreeComponent>(made.actor);
    made.blackboard = blackboard ? blackboard.Value() : ObjectHandle{};
    made.tree = tree ? tree.Value() : ObjectHandle{};
    return made;
}

} // namespace

TEST(RegenerationHandles_AiBlackboardAndBrain) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed{logs.logs};
    EqsWorld world;
    REQUIRE(world.Start());
    World& current = world.Current();
    const Brain first = SpawnBrain(current);
    const Brain second = SpawnBrain(current);
    REQUIRE(!first.tree.IsNull() && !second.blackboard.IsNull());
    auto bound = current.With<BehaviorTreeComponent>(
        first.tree, [](BehaviorTreeComponent& value) noexcept { return value.Blackboard(); });
    REQUIRE(bound);
    CHECK(bound.Value() == first.blackboard);

    // blackboard 재생성: tree가 새 blackboard를 본다(서 있으므로 Warning 없음).
    Pair blackboards{first.blackboard, second.blackboard};
    auto moved = current.RemapRegeneratedHandles(&RemapPair, &blackboards);
    REQUIRE(moved);
    CHECK(moved.Value() >= 1u);
    auto rebound = current.With<BehaviorTreeComponent>(
        first.tree, [](BehaviorTreeComponent& value) noexcept { return value.Blackboard(); });
    REQUIRE(rebound);
    CHECK(rebound.Value() == second.blackboard);
    CHECK(logs.Count(LogLevel::Warning, ObserversLost) == 0);

    // brain 재생성: blackboard가 새 brain을 본다.
    Pair brains{first.tree, second.tree};
    REQUIRE(current.RemapRegeneratedHandles(&RemapPair, &brains));
    auto brain = current.With<BlackboardComponent>(
        first.blackboard, [](BlackboardComponent& value) noexcept { return value.Brain(); });
    REQUIRE(brain);
    CHECK(brain.Value() == second.tree);
}

} // namespace rocks::eqs_test::regeneration_file
