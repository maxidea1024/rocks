#include "StateTreeComponentAssetTestSupport.h"
#include "StateTreeComponentTestSupport.h"

// StateTreeComponent의 로드와 시작이 엇갈리는 시험이다(Docs/Design/StateTree 12.7절, SR6c): 등록
// 전의 시작, 노드가 부른 시작, 로드 중에 바꾸기, 일부만 끝난 표, 쓸 수 없는 에셋.
namespace rocks::test {

namespace state_tree_component_asset_order_tests_file {

namespace {

using namespace gameplay_state_tree_test;

constexpr uint32 PumpRounds = 100;

constexpr const char* WaitsInfo = "State Tree start of actor {Owner} waits for its assets";
constexpr const char* ReentrantError =
    "State Tree ({Asset}) can't be started from inside its own update";
constexpr const char* SubObjectWarning =
    "State Tree {Asset} is not loaded: sub-object paths are not supported";
constexpr const char* SchemaError =
    "State Tree ({Asset}) can't run on actor {Owner} because its schema is not a component "
    "schema";
constexpr const char* NoRootError = "State Tree ({Asset}) has no root state";
constexpr const char* LinkedWarning =
    "State Tree ({Asset}) can't prepare one of its linked state trees: {Error}";

// 요청한 읽기를 시작시킨 뒤 첫 것만 끝내고, slot의 통지가 올 때까지 돌린다.
bool FinishFirst(AssetBrainScene& scene, uint32 slot) noexcept {
    if (!scene.trees.cooked.manager->Pump()) {
        return false;
    }

    scene.trees.cooked.io.Complete(1);
    for (uint32 round = 0; round < PumpRounds && scene.Waits(slot); ++round) {
        scene.trees.cooked.worker.RunAll();
        if (!scene.trees.cooked.manager->Pump()) {
            return false;
        }
    }

    return !scene.Waits(slot);
}

} // namespace

// 등록하기 전에 시작하라고 하면 요청도 하기 전이다. 로드가 끝나면 시작한다.
TEST(StateTreeComponentAssetOrder_StartBeforeRegistration) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    REQUIRE(scene.Spawn([&](StateTreeComponent& component) noexcept {
        StateTreeSoftReference reference(scene.world.allocator);
        component.SetStartLogicAutomatically(false);
        const bool set =
            scene.Refer(GuardTree, reference) && component.SetStateTreeReference(reference).IsOk();
        component.StartLogic();
        return set && !component.IsRunning();
    }));
    CHECK(scene.logs.Count(LogLevel::Info, WaitsInfo) == 1);
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Root.Low"));
}

// 노드가 부른 시작은 로드를 기다리는 중이어도 거부한다. 나중에 시작하지도 않는다.
TEST(StateTreeComponentAssetOrder_StartFromANodeWhileLoading) {
    ActorTree code(GeneratedType<StateTreeComponentSchema>::Id());
    AssetBrainScene scene;
    ActionAt action(TestCall::ExitState, [&](StateTreeExecutionContext&) noexcept {
        CHECK(scene.Pending());
        scene.Start();
    });
    ProbeTask* const task = code.Get<ProbeTask>(code.Task(code.root, "T"));
    REQUIRE(code.ready && task != nullptr && scene.Open());
    task->callback = &action;
    const SharedPtr<const StateTreeTemplate> templ = code.Build();
    REQUIRE(templ.Get() != nullptr);
    REQUIRE(scene.Spawn([&](StateTreeComponent& component) noexcept {
        return component.SetStateTree(templ).IsOk();
    }));
    REQUIRE(scene.Settle());
    REQUIRE(scene.Running() && scene.Override("Game.Mode", ArcherTree));
    CHECK(scene.On([](StateTreeComponent& component) noexcept {
        component.StopLogic("test");
        return !component.IsRunning();
    }));
    CHECK(action.Done() && scene.Pending());
    CHECK(scene.logs.Count(LogLevel::Error, ReentrantError) == 1);
    CHECK(scene.logs.Count(LogLevel::Info, WaitsInfo) == 0);
    REQUIRE(scene.Settle());
    CHECK(!scene.Running());
}

// 로드하는 동안 에셋을 바꾸면 뒤의 것만 돈다.
TEST(StateTreeComponentAssetOrder_ReferenceChangesWhileLoading) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    scene.trees.cooked.io.hold = true;
    REQUIRE(scene.SpawnTree(GuardTree));
    CHECK(scene.On([&](StateTreeComponent& component) noexcept {
        StateTreeSoftReference reference(scene.world.allocator);
        return scene.Refer(CallerTree, reference) &&
               component.SetStateTreeReference(reference).IsOk() && component.IsLoadPending();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Call.Root.Low"));
}

// 표는 새 항목을 모두 로드한 뒤 한 번에 바뀐다. 쓸 수 없는 항목의 상태는 선택되지 않는다.
TEST(StateTreeComponentAssetOrder_OverridesChangeTogether) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(CallerTree) && scene.Settle());
    CHECK(scene.PathIs("Root.Call.Root.Low"));
    scene.trees.cooked.io.hold = true;
    CHECK(scene.On([&](StateTreeComponent& component) noexcept {
        Array<StateTreeSoftReferenceOverride> list(scene.world.allocator);
        StateTreeSoftReferenceOverride first(scene.world.allocator);
        StateTreeSoftReferenceOverride second(scene.world.allocator);
        first.stateTag = scene.tags.Of("Game.Mode");
        second.stateTag = scene.tags.Of("Other");
        return scene.Refer(ArcherTree, first.reference) &&
               scene.Refer(ForeignTree, second.reference) && list.TryPushBack(Move(first)).IsOk() &&
               list.TryPushBack(Move(second)).IsOk() &&
               component.SetLinkedStateTreeOverrides(list.View()).IsOk();
    }));
    REQUIRE(FinishFirst(scene, ComponentStateTreeOverrideSlotFirst));
    CHECK(scene.Waits(ComponentStateTreeOverrideSlotFirst + 1));
    scene.Start();
    CHECK(scene.PathIs("Root.Call.Root.Low"));

    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Call.Root.Low"));
    CHECK(scene.logs.Count(LogLevel::Error, SchemaError) == 1);
    scene.Start();
    CHECK(scene.PathIs("Root.Call.Bow.Low"));

    // 바뀐 자리와 로드하지 못했던 자리를 다시 로드한다.
    REQUIRE(scene.Override("Game.Mode", GuardTree, &HighValue));
    CHECK(scene.Waits(ComponentStateTreeOverrideSlotFirst));
    REQUIRE(scene.Settle());
    CHECK(scene.logs.Count(LogLevel::Error, SchemaError) == 2);
    scene.Start();
    CHECK(scene.PathIs("Root.Call.Root.High"));

    REQUIRE(scene.Override("Game.Mode", ForeignTree) && scene.Settle());
    CHECK(scene.logs.Count(LogLevel::Error, SchemaError) == 4);
    scene.Start();
    CHECK(scene.PathIs("Root.Fallback"));
}

// 하위 객체는 가리킬 수 없다. Actor는 tree 없이 시작한다.
TEST(StateTreeComponentAssetOrder_SubObjectPath) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    REQUIRE(scene.Spawn([&](StateTreeComponent& component) noexcept {
        StateTreeSoftReference reference(scene.world.allocator);
        return reference.asset.TryAssign(TreeAsset(GuardTree), "Root").IsOk() &&
               component.SetStateTreeReference(reference).IsOk();
    }));
    CHECK(!scene.Pending());
    CHECK(scene.logs.Count(LogLevel::Warning, SubObjectWarning) == 1);
    REQUIRE(scene.Settle());
    CHECK(scene.world.Playing(scene.actor) && !scene.Running());
}

// 연결 에셋 하나를 만들지 못하면 그 에셋을 부르는 상태만 선택되지 않는다.
TEST(StateTreeComponentAssetOrder_BrokenLinkedAsset) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(BrokenCallerTree) && scene.Settle());
    CHECK(scene.PathIs("Root.Fallback"));
    CHECK(scene.logs.Count(LogLevel::Error, NoRootError) == 1);
    CHECK(scene.logs.Count(LogLevel::Warning, LinkedWarning) == 1);
}

} // namespace state_tree_component_asset_order_tests_file

} // namespace rocks::test
