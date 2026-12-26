#include "BtRunStateTreeTestSupport.h"

#include <Ai/BehaviorTree/BtDecorator.generated.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.generated.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

// 실행 중에 정한 StateTree를 돌리는 behavior tree task의 시험이다(Docs/Design/StateTree 12.9절,
// SR6e).
namespace rocks::test {

namespace bt_run_dynamic_state_tree_tests_file {

namespace {

using namespace gameplay_state_tree_test;

constexpr const char* NoTreeWarning =
    "Behavior tree ({Asset}) task ({Node}) has no state tree to run";
constexpr const char* ReplacedInfo = "Replaced state tree in {Node} with {StateTree}";
constexpr StringView NoTreeText = "state tree: None";
constexpr float LongInterval = 100.0f;

tags::Tag TagOf(uint64 number) noexcept {
    tags::Tag tag;
    tag.id = Guid{0x4254535400000000ull, number};
    return tag;
}

// 갈아 끼울 다른 tree다(Root[T]).
struct OtherTree : ActorTree {
    OtherTree() noexcept : ActorTree(GeneratedType<StateTreeComponentSchema>::Id()) {
        ready = ready && !Task(root, "T").IsNull();
    }

    uint32 Count(TestCall call) const noexcept {
        return log.Count("T", call);
    }
};

// Main이 [Wait, Dynamic, Next]다.
struct DynamicScene : RunScene {
    DynamicScene() noexcept {
        ready = ready && !behavior.AddProbe(main, "Wait").IsNull() &&
                behavior.AddDynamic(main, "Dynamic", TagOf(1));
    }

    bool Set(ActorTree& next) noexcept {
        return SetDynamic(TagOf(1), MakeSetup(world.allocator, next.Build()));
    }

    // Wait를 끝낸다.
    void Go() noexcept {
        behavior.control.For("Wait").finishOnTick = true;
    }
};

} // namespace

// 정한 tree를 돌린다. 도는 중에 바꾸면 앞의 것을 멈추고 새것을 돌린다. 비우면 실패한다.
TEST(BtRunDynamicStateTree_Replaces) {
    state_tree_test::TreeLogs logs(LogLevel::Info);
    LogInstallScope installed(logs.logs);
    OtherTree next;
    DynamicScene scene;
    REQUIRE(scene.ready && next.ready && scene.Start() && scene.Reaches("Wait"));
    CHECK(scene.Describes("Dynamic", NoTreeText));
    CHECK(scene.Set(scene.tree) && !scene.Describes("Dynamic", NoTreeText));
    CHECK(logs.Count(LogLevel::Info, ReplacedInfo) == 1);
    CHECK(scene.Count(TestCall::EnterState) == 0);
    scene.Go();
    REQUIRE(scene.Reaches("Dynamic"));
    CHECK(scene.Count(TestCall::EnterState) == 1);

    CHECK(scene.Set(next));
    scene.world.Frames(3);
    CHECK(scene.world.ActiveTasksAre(scene.brain, "Dynamic"));
    CHECK(scene.Count(TestCall::ExitState) == 1 && scene.Count(TestCall::EnterState) == 1);
    CHECK(next.Count(TestCall::EnterState) == 1 && next.Count(TestCall::ExitState) == 0);

    CHECK(scene.SetDynamic(TagOf(1), {}));
    CHECK(scene.Reaches("Other") && next.Count(TestCall::ExitState) == 1);
    CHECK(logs.Count(LogLevel::Warning, NoTreeWarning) == 1);
}

// 병렬 composite의 main task는 배경 가지를 끊지 않고 tree만 바꾼다. 간격이 길어도 바로 바꾼다.
TEST(BtRunDynamicStateTree_ReplacesInParallel) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    OtherTree next;
    RunScene scene;
    REQUIRE(!scene.behavior.AddProbe(scene.main, "Wait").IsNull());
    const ObjectHandle both = scene.behavior.Add<BtSimpleParallel>(scene.main, "Both");
    REQUIRE(scene.ready && next.ready && scene.behavior.AddDynamic(both, "Dynamic", TagOf(1)));
    REQUIRE(!scene.behavior.AddProbe(both, "Background").IsNull());
    REQUIRE(scene.Start() && scene.Reaches("Wait"));
    const SharedPtr<BtStateTreeSetup> slow = MakeSetup(scene.world.allocator, scene.tree.Build());
    REQUIRE(slow);
    slow->interval = LongInterval;
    REQUIRE(scene.SetDynamic(TagOf(1), slow));
    scene.behavior.control.For("Wait").finishOnTick = true;
    REQUIRE(scene.Reaches("Background (Dynamic)"));
    scene.world.Frames(3);
    CHECK(scene.Count(TestCall::EnterState) == 1);

    CHECK(scene.SetDynamic(TagOf(1), MakeSetup(scene.world.allocator, next.Build())));
    CHECK(scene.Count(TestCall::ExitState) == 0);
    scene.world.Frames(3);
    CHECK(scene.world.ActiveTasksAre(scene.brain, "Background (Dynamic)"));
    CHECK(scene.Count(TestCall::ExitState) == 1 && scene.Count(TestCall::EnterState) == 1);
    CHECK(next.Count(TestCall::EnterState) == 1 && next.Count(TestCall::ExitState) == 0);

    CHECK(scene.SetDynamic(TagOf(1), {}));
    CHECK(scene.Reaches("Other") && next.Count(TestCall::ExitState) == 1);
    CHECK(logs.Count(LogLevel::Warning, NoTreeWarning) == 1);
}

// tree의 노드가 자기 task의 tree를 바꿔도 그 Tick이 끝난 뒤에 바뀐다.
TEST(BtRunDynamicStateTree_ReplacedByItsNode) {
    for (const bool parallel : {false, true}) {
        OtherTree next;
        RunScene scene;
        const ObjectHandle parent =
            parallel ? scene.behavior.Add<BtSimpleParallel>(scene.main, "Both") : scene.main;
        REQUIRE(scene.ready && next.ready);
        REQUIRE(scene.behavior.AddDynamic(parent, "Dynamic", TagOf(1)));
        REQUIRE(!parallel || !scene.behavior.AddProbe(parent, "Background").IsNull());
        const SharedPtr<BtStateTreeSetup> other = MakeSetup(scene.world.allocator, next.Build());
        ActionAt action(TestCall::Tick, [&](StateTreeExecutionContext&) noexcept {
            CHECK(scene.SetDynamic(TagOf(1), other));
            CHECK(scene.Count(TestCall::ExitState) == 0);
        });
        scene.task->callback = &action;
        const SharedPtr<BtStateTreeSetup> first =
            MakeSetup(scene.world.allocator, scene.tree.Build());
        REQUIRE(other && first && scene.Start());
        REQUIRE(scene.SetDynamic(TagOf(1), first));
        const StringView active = parallel ? "Background (Dynamic)" : "Dynamic";
        REQUIRE(scene.Reaches(active));
        CHECK(scene.world.RunUntil([&]() noexcept { return action.Done(); }));
        scene.world.Frames(3);
        CHECK(scene.world.ActiveTasksAre(scene.brain, active));
        CHECK(scene.Count(TestCall::EnterState) == 1 && scene.Count(TestCall::ExitState) == 1);
        CHECK(next.Count(TestCall::EnterState) == 1 && next.Count(TestCall::ExitState) == 0);
    }
}

// 나가는 노드가 behavior tree를 멈추거나 다른 트리로 바꾸면 중단이 끝난 뒤에 그렇게 된다.
TEST(BtRunDynamicStateTree_ExitChangesTheBehaviorTree) {
    for (const bool replaces : {false, true}) {
        OtherTree next;
        DynamicScene scene;
        BehaviorAsset another(scene.tree, SubBehaviorId);
        const ObjectHandle root = another.Add<BtSequence>({}, "AnotherRoot");
        REQUIRE(scene.ready && next.ready && !another.AddProbe(root, "Else").IsNull());
        auto anotherSet = another.Build();
        REQUIRE(anotherSet);
        ActionAt action(TestCall::ExitState, [&](StateTreeExecutionContext&) noexcept {
            if (replaces) {
                CHECK(scene.world.StartTree(scene.brain, anotherSet.Value()));
            } else {
                scene.world.StopTree(scene.brain);
            }

            CHECK(scene.world.Started(scene.brain));
        });
        scene.task->callback = &action;
        REQUIRE(scene.Start() && scene.Reaches("Wait") && scene.Set(scene.tree));
        // 앞 트리의 template은 도는 component만 쥔다.
        scene.built = {};
        scene.Go();
        REQUIRE(scene.Reaches("Dynamic") && scene.Set(next));
        scene.world.Frames(3);
        CHECK(action.Done() && next.Count(TestCall::EnterState) == 0);
        CHECK(scene.Count(TestCall::ExitState) == 1);
        CHECK(scene.world.Started(scene.brain) == replaces);
        CHECK(scene.world.ActiveTasksAre(scene.brain, replaces ? "Else" : "None"));
        // another가 scene보다 먼저 사라진다.
        scene.world.StopTree(scene.brain);
    }
}

// 정하지 않으면 실패한다. 맞는 task가 없으면 거짓이다.
TEST(BtRunDynamicStateTree_NeedsAMatchingTag) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    DynamicScene scene;
    REQUIRE(scene.ready && scene.behavior.AddDynamic(scene.main, "Untagged", {}));
    REQUIRE(scene.Start() && scene.Reaches("Wait"));
    const SharedPtr<BtStateTreeSetup> setup = MakeSetup(scene.world.allocator, scene.tree.Build());
    REQUIRE(setup);
    CHECK(!scene.SetDynamic(TagOf(2), setup));
    CHECK(!scene.SetDynamic({}, setup));
    CHECK(scene.Describes("Dynamic", NoTreeText) && scene.Describes("Untagged", NoTreeText));
    scene.Go();
    CHECK(scene.Reaches("Other") && logs.Count(LogLevel::Warning, NoTreeWarning) == 1);
}

// startingNode가 있으면 그 아래의 task만 바꾼다.
TEST(BtRunDynamicStateTree_StartingNode) {
    DynamicScene scene;
    const ObjectHandle inner = scene.behavior.Add<BtSequence>(scene.main, "Inner");
    REQUIRE(scene.ready && scene.behavior.AddDynamic(inner, "Deep", TagOf(1)));
    REQUIRE(scene.Start() && scene.Reaches("Wait"));
    const SharedPtr<BtStateTreeSetup> setup = MakeSetup(scene.world.allocator, scene.tree.Build());
    REQUIRE(setup);
    CHECK(scene.SetDynamic(TagOf(1), setup, "Inner"));
    CHECK(scene.Describes("Dynamic", NoTreeText) && !scene.Describes("Deep", NoTreeText));
    CHECK(scene.SetDynamic(TagOf(1), setup));
    CHECK(!scene.Describes("Dynamic", NoTreeText));
}

// 문맥 data 함수는 시작, Tick, 멈춤마다 task의 태그와 함께 불린다.
TEST(BtRunDynamicStateTree_ContextFunction) {
    DynamicScene scene;
    REQUIRE(scene.ready && scene.Start() && scene.Reaches("Wait"));
    uint32 calls = 0;
    bool matches = true;
    const SharedPtr<BtStateTreeSetup> setup = MakeSetup(scene.world.allocator, scene.tree.Build());
    REQUIRE(setup);
    setup->setContextData = BtStateTreeContextDelegate::CreateLambda(
        [&](StateTreeExecutionContext& context, BehaviorTreeComponent& owner,
            const tags::Tag& tag) noexcept {
            ++calls;
            // 기본 문맥 data는 이미 들어 있다.
            matches = matches && tag == TagOf(1) && owner.Handle() == scene.brain &&
                      context.ContextDataByName(StateTreeComponentSchema::ActorName).Handle() ==
                          owner.GetOwner();
        });
    REQUIRE(scene.SetDynamic(TagOf(1), setup));
    scene.Go();
    REQUIRE(scene.Reaches("Dynamic"));
    const uint32 started = calls;
    CHECK(started >= 1);
    scene.world.Frames(3);
    CHECK(calls == started + 3);
    scene.world.StopTree(scene.brain);
    CHECK(calls == started + 4 && matches && scene.Count(TestCall::ExitState) == 1);
}

// 하위 트리의 task에 정한 tree는 그 트리를 내렸다가 다시 올려도 남는다.
TEST(BtRunDynamicStateTree_KeptBySubtree) {
    RunScene scene;
    BehaviorAsset sub(scene.tree, SubBehaviorId);
    const ObjectHandle subMain = sub.Add<BtSequence>({}, "SubMain");
    const ObjectHandle call = scene.behavior.Add<BtTaskRunBehavior>(scene.main, "Call");
    REQUIRE(scene.ready && !sub.AddProbe(subMain, "Wait").IsNull() &&
            sub.AddDynamic(subMain, "Dynamic", TagOf(1)));
    REQUIRE(asset_test::WithBorrow<BtTaskRunBehavior>(
        scene.tree.scene.registry, call, [&](BtTaskRunBehavior& value) noexcept {
            return scene.tree.scene.registry
                .SetReference(scene.tree.scene.access, call, value.behaviorAsset, sub.tree)
                .IsOk();
        }));
    REQUIRE(scene.Start(BtExecutionMode::Looped) && scene.Reaches("Wait"));
    REQUIRE(scene.SetDynamic(TagOf(1), MakeSetup(scene.world.allocator, scene.tree.Build())));

    // Wait가 실패하면 하위 트리를 내리고 Other로 간다. Other가 끝나면 뿌리부터 다시 돈다.
    ai_fixture::TestNodeControl& wait = sub.control.For("Wait");
    wait.finishOnTick = true;
    wait.tickResult = BtNodeResult::Failed;
    REQUIRE(scene.Reaches("Other"));
    wait.finishOnTick = false;
    scene.behavior.control.For("Other").finishOnTick = true;
    REQUIRE(scene.Reaches("Wait"));
    CHECK(!scene.Describes("Dynamic", NoTreeText));
    wait.tickResult = BtNodeResult::Succeeded;
    wait.finishOnTick = true;
    CHECK(scene.Reaches("Dynamic") && scene.Count(TestCall::EnterState) == 1);
    // sub가 scene보다 먼저 사라진다.
    scene.world.StopTree(scene.brain);
}

} // namespace bt_run_dynamic_state_tree_tests_file

} // namespace rocks::test
