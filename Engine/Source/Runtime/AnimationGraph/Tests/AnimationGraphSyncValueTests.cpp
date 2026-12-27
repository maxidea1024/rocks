#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/Nodes/AnimationSyncBetweenProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncBetweenProperties.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.h>

#include <Base/InitializerList.h>

// 조건이 읽는 동기 그룹이다: 값 노드 셋, requiredSyncGroup, 자동 전이의
// 때(Docs/Design/AnimationGraph 18.8절).
namespace animation_graph_sync_value_tests {

using namespace animation_graph_play_test;

constexpr double Frame = 0.125;

// A는 Feet 그룹에서 1초 걸음(L 0.25초, R 0.75초)을 재생하고 B는 그룹 밖에 있다. 전이는 섞지 않는다.
struct StepScene : MachineScene {
    explicit StepScene(bool hasMarkers = true, bool loop = true) noexcept {
        CHECK(AddSlide(0.0f, SlideDistance));
        const uint32 walk = LastClip();
        if (hasMarkers) {
            CHECK(clips.AddMarker(walk, "L", 0.25f) && clips.AddMarker(walk, "R", 0.75f));
        }

        a = Play("A", walk, {}, loop);
        stateClips.Last().options.syncMethod = AnimationSyncMethod::Group;
        stateClips.Last().options.syncGroup = "Feet";
        b = Hold("B", 0.0f);
    }

    uint32 Between(StringView previous, StringView next, bool ordered = true,
                   StringView group = "Feet") noexcept {
        const uint32 command = t.Command(AnimationSyncBetweenMarkersNodeKey, {});
        CommandProperties<AnimationSyncBetweenProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("syncGroup", group) && writer.WriteText("previous", previous) &&
                   writer.WriteText("next", next) && writer.WriteBool("ordered", ordered);
        });
        return command;
    }

    uint32 Marker(StringView key, StringView marker, StringView group = "Feet") noexcept {
        const uint32 command = t.Command(key, {});
        CommandProperties<AnimationSyncMarkerProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("syncGroup", group) && writer.WriteText("marker", marker);
        });
        return command;
    }

    AnimationProgramCondition When(uint32 command) noexcept {
        return MakeCondition(t, TableBuilder::Result(command), {command});
    }

    template <typename Condition>
    void Leave(const Condition& condition, StringView requiredSyncGroup = {}) noexcept {
        TransitionOptions options;
        options.seconds = 0.0f;
        options.requiredSyncGroup = requiredSyncGroup;
        (void)machine.Go(a, b, condition, options);
    }

    // Frame씩 갱신해 B에 들어간 갱신이 몇째인지다. 들어가지 않으면 0이다.
    uint32 UpdatesToLeave() noexcept {
        constexpr uint32 Most = 24;
        CHECK(StartMachine());
        for (uint32 update = 1; update <= Most; ++update) {
            CHECK(Advance(Frame));
            if (IsIn("B")) {
                return update;
            }
        }

        return 0;
    }

    uint32 a = 0;
    uint32 b = 0;
};

TEST(AnimationGraphSyncValue_BetweenMarkers) {
    struct Case {
        StringView previous;
        StringView next;
        bool ordered = true;
        StringView group = "Feet";
        uint32 updates = 0;
    };

    // k번째 갱신은 (k − 1) × 0.125초의 지점을 본다. 처음에는 본 것이 없다.
    const Case cases[] = {
        {"R", "L", true, "Feet", 2},  {"L", "R", true, "Feet", 3}, {"L", "R", false, "Feet", 2},
        {"L", "L", false, "Feet", 0}, {"l", "r", true, "Feet", 3}, {"L", "R", true, "Hands", 0},
    };
    for (const Case& each : cases) {
        StepScene scene;
        scene.Leave(scene.When(scene.Between(each.previous, each.next, each.ordered, each.group)));
        CHECK(scene.UpdatesToLeave() == each.updates);
    }
}

TEST(AnimationGraphSyncValue_MarkerPassed) {
    const auto play = [](StringView marker, StringView group, bool hasMarkers) noexcept {
        StepScene scene(hasMarkers);
        scene.Leave(scene.When(scene.Marker(AnimationSyncMarkerPassedNodeKey, marker, group)));
        return scene.UpdatesToLeave();
    };
    CHECK(play("L", "Feet", true) == 3);
    CHECK(play("R", "Feet", true) == 7);
    CHECK(play("X", "Feet", true) == 0);
    CHECK(play("L", "Hands", true) == 0);
    CHECK(play("L", "Feet", false) == 0);
}

TEST(AnimationGraphSyncValue_MarkerTime) {
    // R까지의 시간이 0.25초 이하고 찾았으면 간다. 0.5초까지 가서야 그렇다.
    const auto play = [](StringView marker) noexcept {
        StepScene scene;
        const uint32 time = scene.Marker(AnimationSyncMarkerTimeNodeKey, marker);
        const AnimationValueRef seconds = TableBuilder::Result(0);
        const AnimationValueRef found = TableBuilder::Result(1);
        // 시간 노드가 결과를 둘 내므로 뒤 명령의 자리는 번호보다 하나 크다.
        const auto resultOf = [](uint32 command) noexcept {
            return TableBuilder::Result(command + 1);
        };
        CHECK(time == 0);
        const uint32 isPast =
            scene.t.Command("Animation.Less.Float", {seconds, scene.t.Constant(-0.2f)});
        const uint32 isFar =
            scene.t.Command("Animation.Greater.Float", {seconds, scene.t.Constant(0.3f)});
        const uint32 either = scene.t.Command("Animation.Or", {resultOf(isPast), resultOf(isFar)});
        const uint32 isNear = scene.t.Command("Animation.Not", {resultOf(either)});
        const uint32 both = scene.t.Command("Animation.And", {resultOf(isNear), found});
        scene.Leave(
            MakeCondition(scene.t, resultOf(both), {time, isPast, isFar, either, isNear, both}));
        return scene.UpdatesToLeave();
    };
    // 0.125초에서 R은 0.375초 뒤가 아니라 앞이라 음수다. 0.5초에서 0.25초 남는다.
    CHECK(play("R") == 5);
    CHECK(play("L") == 2);
    // 찾지 못하면 0이지만 Found가 거짓이다.
    CHECK(play("X") == 0);
}

TEST(AnimationGraphSyncValue_ARequiredGroupHoldsTheTransition) {
    const auto play = [](StringView group, bool hasMarkers, bool loop) noexcept {
        StepScene scene(hasMarkers, loop);
        scene.Leave(scene.always, group);
        return scene.UpdatesToLeave();
    };
    CHECK(play("", true, true) == 1);
    // 처음에는 앞 갱신의 지점이 없다.
    CHECK(play("Feet", true, true) == 2);
    CHECK(play("Feet", false, true) == 2);
    CHECK(play("Hands", true, true) == 0);
    // 반복하지 않으면 첫 마커에 닿을 때까지 기다린다.
    CHECK(play("Feet", true, false) == 3);
    CHECK(play("Feet", false, false) == 2);
}

TEST(AnimationGraphSyncValue_AnAutomaticTransitionWaitsForTheGroup) {
    const auto play = [](StringView group) noexcept {
        StepScene scene(true, false);
        TransitionOptions options;
        options.seconds = 0.5f;
        options.requiredSyncGroup = group;
        (void)scene.machine.GoAtEnd(scene.a, scene.b, options);
        return scene.UpdatesToLeave();
    };
    // 0.5초 남았을 때 간다. 두 마커의 사이라 그룹이 있어도 같다.
    CHECK(play("") == 5);
    CHECK(play("Feet") == 5);
    CHECK(play("Hands") == 0);
}

// 따르는 재생의 자동 전이는 자기 빠르기가 아니라 실제로 가는 빠르기로 끝을 안다.
TEST(AnimationGraphSyncValue_AFollowersAutomaticTransitionUsesItsRealSpeed) {
    const auto play = [](bool isSynced) noexcept {
        // 상태의 걸음은 1초이고, 이끄는 2초 걸음에 맞추면 절반의 빠르기로 간다.
        StepScene scene(false, false);
        CHECK(scene.clips.AddStill(1, 2));
        const uint32 slow = scene.LastClip();
        TransitionOptions options;
        options.seconds = 0.25f;
        (void)scene.machine.GoAtEnd(scene.a, scene.b, options);
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.Blend(2, 3, scene.t.Constant(0.25f));
        PlayOptions leader;
        leader.syncMethod = isSynced ? AnimationSyncMethod::Group : AnimationSyncMethod::None;
        leader.syncGroup = "Feet";
        (void)scene.PlayClip(slow, leader);
        (void)scene.AddMachine();
        CHECK(scene.Start());
        uint32 update = 1;
        while (update < 32 && scene.Advance(Frame) && scene.IsIn("A")) {
            ++update;
        }

        return update;
    };
    // 6번 가면 0.75초라 0.25초 남는다. 맞춘 재생은 0.25초를 가는 데 0.5초가 걸리므로 0.875초까지
    // 가야 한다. 14번이다.
    CHECK(play(false) == 7);
    CHECK(play(true) == 15);
}

// 값 노드를 가중에 바로 이은 그래프다. 조건 밖에서도 앞 갱신의 지점을 본다.
TEST(AnimationGraphSyncValue_WorksOutsideAMachine) {
    MachineScene scene;
    CHECK(scene.AddHold(0.0f) && scene.AddHold(8.0f));
    CHECK(scene.clips.AddMarker(0, "L", 0.25f) && scene.clips.AddMarker(0, "R", 0.75f));
    const uint32 time = scene.t.Command(AnimationSyncMarkerTimeNodeKey, {});
    scene.CommandProperties<AnimationSyncMarkerProperties>([](NodePropertyWriter& writer) noexcept {
        return writer.WriteText("syncGroup", "Feet") && writer.WriteText("marker", "R");
    });
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, TableBuilder::Result(time), {time});
    PlayOptions walk;
    walk.syncMethod = AnimationSyncMethod::Group;
    walk.syncGroup = "Feet";
    (void)scene.PlayClip(0, walk);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Step(0.5), 0.0f, PlayTolerance));
    // 앞 갱신이 끝난 0.5초에서 R까지 0.25초다.
    CHECK(Near(scene.Step(0.125), 2.0f, PlayTolerance));
    CHECK(Near(scene.Step(0.125), 1.0f, PlayTolerance));
}

} // namespace animation_graph_sync_value_tests
