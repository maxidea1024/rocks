#include "StateTreeComponentAssetTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>

// 다시 저장된 State Tree 에셋을 컴포넌트가 쓰는 때의 시험이다(Docs/Design/StateTree 12.7절).
using namespace rocks;
using namespace rocks::gameplay_state_tree_test;

namespace {

constexpr TreeVersion Refreshable{.refreshable = true};
// 기본값 1로도 High에 들어가는 판이다.
constexpr TreeVersion LowBar{.highValue = 0};
constexpr TreeVersion Unreadable{.emptyArcher = true};
constexpr TreeVersion WrongSchema{.foreignArcher = true};

} // namespace

TEST(StateTreeRefresh_NextStartUsesTheNewVersion) {
    AssetBrainScene scene(Refreshable);
    REQUIRE(scene.Open());
    CookedTrees next(scene.tags, LowBar);
    REQUIRE(scene.SpawnTree(ArcherTree) && scene.Settle());
    scene.Start();
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Bow.Low"));

    // 도는 tree는 바뀌지 않는다.
    REQUIRE(scene.Refresh(next, ArcherTree));
    CHECK(scene.Running() && !scene.Pending() && scene.PathIs("Bow.Low"));

    // 도는 중의 다시 시작도 가진 것으로 한다.
    scene.Start();
    CHECK(scene.Running() && scene.PathIs("Bow.Low"));

    // 새 판은 이미 로드했으므로 멈춘 뒤의 시작이 기다리지 않는다.
    scene.Stop();
    scene.Start();
    CHECK(scene.Running() && !scene.Pending() && scene.PathIs("Bow.High"));
}

TEST(StateTreeRefresh_UnusableVersionKeepsTheTree) {
    for (const TreeVersion& unusable : {Unreadable, WrongSchema}) {
        AssetBrainScene scene(Refreshable);
        REQUIRE(scene.Open());
        CookedTrees broken(scene.tags, unusable);
        CookedTrees repaired(scene.tags, LowBar);
        REQUIRE(scene.SpawnTree(ArcherTree) && scene.Settle());
        const ObjectHandle first = scene.Held();
        REQUIRE(!first.IsNull() && scene.Refresh(broken, ArcherTree));
        CHECK(scene.Held() == first);
        scene.Start();
        CHECK(scene.Running() && scene.PathIs("Bow.Low"));

        // 고쳐 저장하면 다시 새 판을 쓴다.
        REQUIRE(scene.Refresh(repaired, ArcherTree));
        const ObjectHandle second = scene.Held();
        CHECK(!second.IsNull() && second != first);

        // 그 뒤에 다시 깨진 것을 저장해도, 시작하지 않은 새 판이 남는다.
        REQUIRE(scene.Refresh(broken, ArcherTree));
        CHECK(scene.Held() == second);
        scene.Stop();
        scene.Start();
        CHECK(scene.Running() && scene.PathIs("Bow.High"));
    }
}

// 부르는 에셋을 만들지 못하는 판은 쓰지 않는다. 쓰면 그 상태를 고를 수 없다.
TEST(StateTreeRefresh_BrokenLinkedTreeKeepsTheTree) {
    AssetBrainScene scene({.workingCaller = true, .refreshable = true});
    REQUIRE(scene.Open());
    CookedTrees broken(scene.tags);
    REQUIRE(scene.SpawnTree(BrokenCallerTree) && scene.Settle());
    const ObjectHandle first = scene.Held();
    REQUIRE(!first.IsNull() && scene.Refresh(broken, BrokenCallerTree));
    CHECK(scene.Held() == first);
    scene.Start();
    CHECK(scene.Running() && scene.PathIs("Root.Call.Root.Low"));
}

// 가진 판도 부르는 에셋이 깨졌으면 새 판이 더 나쁘지 않다. 다른 곳을 고친 것이 막히지 않게 쓴다.
TEST(StateTreeRefresh_BrokenLinkReplacesABrokenLink) {
    AssetBrainScene scene(Refreshable);
    REQUIRE(scene.Open());
    CookedTrees again(scene.tags, {.taggedCaller = true});
    CookedTrees repaired(scene.tags, {.workingCaller = true});
    REQUIRE(scene.SpawnTree(BrokenCallerTree) && scene.Settle());
    const ObjectHandle first = scene.Held();
    REQUIRE(!first.IsNull() && scene.Refresh(again, BrokenCallerTree));
    CHECK(!scene.Held().IsNull() && scene.Held() != first);
    REQUIRE(scene.Refresh(repaired, BrokenCallerTree));
    scene.Stop();
    scene.Start();
    CHECK(scene.Running() && scene.PathIs("Root.Call.Root.Low"));
}

// 미룬 멈춤이 있으면 그것을 먼저 끝내고 새 판으로 시작한다. 멈춤을 들은 쪽이 시작했으면 한 번이다.
TEST(StateTreeRefresh_FinishesAPostponedStopFirst) {
    for (const bool listenerStarts : {false, true}) {
        // 엔진이 끝날 때도 알림이 오므로 scene보다 오래 산다.
        struct {
            bool listening = true;
            uint32 starts = 0;
            uint32 stops = 0;
            // 시작마다 seed가 다르다.
            RandomStreamState started;
        } heard;
        AssetBrainScene scene(Refreshable);
        REQUIRE(scene.Open());
        CookedTrees next(scene.tags, LowBar);
        REQUIRE(scene.SpawnTree(ArcherTree) && scene.Settle());
        scene.Start();
        REQUIRE(scene.PathIs("Bow.Low") && scene.Refresh(next, ArcherTree));
        const auto random = [&]() noexcept {
            RandomStreamState state;
            (void)scene.On([&](StateTreeComponent& component) noexcept {
                state = component.InstanceData().ExecutionState().random.GetState();
                return true;
            });
            return state;
        };
        StateTreeWeakExecutionContext weak;
        REQUIRE(scene.On([&](StateTreeComponent& component) noexcept {
            // 시험이 노드 대신 약한 문맥을 만든다.
            auto& data = const_cast<StateTreeInstanceData&>(component.InstanceData());
            weak =
                StateTreeExecutionContext(data, &scene.tags.dictionary).MakeWeakExecutionContext();
            return component.runStatusChanged
                .TryAddLambda([&](StateTreeRunStatus status) noexcept {
                    if (!heard.listening) {
                        return;
                    }

                    if (status == StateTreeRunStatus::Running) {
                        ++heard.starts;
                    } else if (status == StateTreeRunStatus::Stopped) {
                        ++heard.stops;
                        if (listenerStarts) {
                            scene.Start();
                            heard.started = random();
                        }
                    }
                })
                .IsOk();
        }));
        REQUIRE(weak.Run([&](StateTreeExecutionContext&) noexcept { scene.Stop(); }));
        CHECK(heard.stops == 0);
        scene.Start();
        CHECK(scene.Running() && scene.PathIs("Bow.High"));
        CHECK(heard.stops == 1 && heard.starts == 1);
        CHECK(!listenerStarts || random() == heard.started);
        heard.listening = false;
    }
}

// 새 판을 받은 뒤 에셋을 비우면 그 판도 버린다.
TEST(StateTreeRefresh_ClearedAssetDropsTheNewVersion) {
    AssetBrainScene scene(Refreshable);
    REQUIRE(scene.Open());
    CookedTrees next(scene.tags, LowBar);
    REQUIRE(scene.SpawnTree(ArcherTree) && scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Bow.Low"));

    // 도는 동안 받은 새 판은 다음 시작까지 남고, 도는 동안에는 에셋을 비울 수 없다.
    REQUIRE(scene.Refresh(next, ArcherTree));
    scene.Stop();
    REQUIRE(scene.On([&](StateTreeComponent& component) noexcept {
        return component.SetStateTreeReference(StateTreeSoftReference(scene.world.allocator))
            .IsOk();
    }));
    scene.Start();
    CHECK(!scene.Running());
}

TEST(StateTreeRefresh_OverridesUseTheNewVersion) {
    AssetBrainScene scene(Refreshable);
    REQUIRE(scene.Open());
    CookedTrees next(scene.tags, LowBar);
    REQUIRE(scene.SpawnTree(CallerTree) && scene.Override("Game.Mode.Fight", ArcherTree) &&
            scene.Settle());
    scene.Start();
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Call.Bow.Low"));

    REQUIRE(scene.Refresh(next, ArcherTree));
    CHECK(scene.Running() && scene.PathIs("Root.Call.Bow.Low"));

    // 도는 tree도 다음에 고를 때 새 판을 쓴다.
    scene.Start();
    CHECK(scene.Running() && scene.PathIs("Root.Call.Bow.High"));
}

TEST(StateTreeRefresh_UnusableOverrideKeepsTheTree) {
    for (const TreeVersion& unusable : {Unreadable, WrongSchema}) {
        AssetBrainScene scene(Refreshable);
        REQUIRE(scene.Open());
        CookedTrees broken(scene.tags, unusable);
        REQUIRE(scene.SpawnTree(CallerTree) && scene.Override("Game.Mode.Fight", ArcherTree) &&
                scene.Settle());
        const ObjectHandle first = scene.Held(ComponentStateTreeOverrideSlotFirst);
        REQUIRE(!first.IsNull() && scene.Refresh(broken, ArcherTree));
        CHECK(scene.Held(ComponentStateTreeOverrideSlotFirst) == first);
        scene.Start();
        CHECK(scene.Running() && scene.PathIs("Root.Call.Bow.Low"));
    }
}
