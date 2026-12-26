#include "AnimationGraphSyncTestScene.h"

#include <Base/InitializerList.h>

// 갱신 사이에 이어지는 것이다: 그룹의 기억, 할당 실패, 무작위(Docs/Design/AnimationGraph 18.6절).
namespace animation_graph_sync_memory_tests {

using namespace animation_graph_play_test;
using Role = AnimationSyncRole;

// 앞 재생이 사라진 갱신에 뒤 재생이 들어온다. 관성 전이가 이렇다. 클립은 재생을 시작하기 전에 모두
// 더한다.
struct HandoverClips : SyncScene {
    HandoverClips() noexcept {
        shortClip = Short();
        longClip = Long();
        Join(0, shortClip, 1.0f);
    }

    void HandTo(uint32 clip) noexcept {
        Stop(0);
        Join(1, clip, 1.0f);
    }

    uint32 shortClip = 0;
    uint32 longClip = 0;
};

TEST(AnimationGraphSyncMemory_ANewLeaderContinues) {
    HandoverClips scene;
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    scene.HandTo(scene.longClip);
    scene.Step(0.125);
    CHECK(scene.Went(1, 1.25, 1.375));
    // 돌아온 재생도 새로 들어온 것이다. 자기 시간이 아니라 그룹의 지점에서 시작한다.
    scene.Stop(1);
    scene.Join(0, scene.shortClip, 1.0f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.1875, 0.3125));
}

TEST(AnimationGraphSyncMemory_ContinuesTheRatio) {
    SyncScene scene;
    const uint32 one = scene.Unmarked(1);
    const uint32 four = scene.Unmarked(4);
    scene.Join(0, one, 1.0f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.375);
    scene.Stop(0);
    scene.Join(1, four, 1.0f);
    scene.Step(0.5);
    CHECK(scene.Went(1, 1.5, 2.0));
}

TEST(AnimationGraphSyncMemory_OwnPositionIgnoresIt) {
    HandoverClips scene;
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    scene.HandTo(scene.longClip);
    scene.board.plays[1].sync.startAtOwnPosition = true;
    scene.Step(0.125);
    CHECK(scene.Went(1, 0.0, 0.125));
}

TEST(AnimationGraphSyncMemory_ABreakForgets) {
    HandoverClips scene;
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    // 아무도 없는 갱신이 끼었다.
    scene.Stop(0);
    scene.Step(0.125);
    scene.HandTo(scene.longClip);
    scene.Step(0.125);
    CHECK(scene.Went(1, 0.0, 0.125));
}

TEST(AnimationGraphSyncMemory_ResetForgets) {
    HandoverClips scene;
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    scene.graph->Reset();
    scene.HandTo(scene.longClip);
    scene.Step(0.125);
    CHECK(scene.Went(1, 0.0, 0.125));
}

TEST(AnimationGraphSyncMemory_AnotherClipIsANewcomer) {
    HandoverClips scene;
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    // 같은 재생이 클립을 바꿨다.
    scene.board.plays[0].clip = scene.longClip;
    scene.Step(0.125);
    CHECK(scene.Went(0, 1.25, 1.375));
}

TEST(AnimationGraphSyncMemory_UsesTheNamesOfTheNewLeader) {
    constexpr MarkerAt LeftOnly[] = {{"L", 0.5f}};
    HandoverClips scene;
    const uint32 left = scene.AddMarked(1, 1, LeftOnly);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    // L만 보면 0.125초는 L의 한 바퀴에서 8분의 1 앞이다.
    scene.HandTo(left);
    scene.Step(0.125);
    CHECK(scene.Went(1, 0.375, 0.5));
}

TEST(AnimationGraphSyncMemory_FallsBackToTheRatio) {
    constexpr MarkerAt Hands[] = {{"X", 0.5f}, {"Y", 1.5f}};
    HandoverClips scene;
    const uint32 hands = scene.AddMarked(1, 2, Hands);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    scene.HandTo(hands);
    scene.Step(0.125);
    CHECK(scene.Went(1, 0.25, 0.375));
}

TEST(AnimationGraphSyncMemory_ARemainingPlaybackCarriesThePlace) {
    constexpr MarkerAt LeftEarly[] = {{"L", 0.25f}};
    constexpr MarkerAt RightMiddle[] = {{"R", 0.5f}};
    SyncScene scene;
    const uint32 left = scene.AddMarked(1, 1, LeftEarly);
    const uint32 longClip = scene.Long();
    const uint32 right = scene.AddMarked(1, 1, RightMiddle);
    scene.Join(0, left, 0.75f);
    scene.Join(1, longClip, 0.25f);
    REQUIRE(scene.StartProbe());
    // L 하나로 맞춘다. 1초 클립의 0초와 2초 클립의 1초가 L의 4분의 1바퀴 앞이다.
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 1.0, 1.25));
    // 새로 이끄는 재생에는 앞에서 이끈 재생과 같은 이름이 없다. 남은 재생의 R이 이어 준다.
    scene.Stop(0);
    scene.Join(2, right, 0.75f);
    scene.Step(0.0625);
    CHECK(scene.Went(2, 0.875, 0.9375) && scene.Went(1, 1.25, 1.375));
}

// --- 할당 ---

// 클립 넷의 그룹 둘이다. 노드가 실패시키는 할당기를 쓴다.
struct SyncFailureScene : SyncScene {
    SyncFailureScene() noexcept : failing(clips.allocator) {
        Join(0, Short(), 0.75f);
        Join(1, Long(), 0.25f);
        Join(2, 0, 0.75f).sync.group = N("Hands");
        Join(3, 1, 0.25f).sync.group = N("Hands");
        unmarked = Unmarked(1);
        AddProbe();
        auto made = Bind(Memory());
        started = made.IsOk();
        CHECK(started);
        if (made) {
            binding = Move(made.Value());
        }
    }

    NFailAllocator failing;
    // 마커가 없는 클립이다. 처음에는 아무도 재생하지 않는다.
    uint32 unmarked = 0;
    bool started = false;
};

TEST(AnimationGraphSyncMemory_AFailedUpdateIsMadeUpLater) {
    constexpr uint64 MaxAttempts = 256;
    SyncFailureScene scene;
    REQUIRE(scene.started);
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    bool updated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !updated; ++attempt) {
        // 자리가 없는 새 인스턴스로 되풀이한다.
        scene.failing.DisableFailure();
        AnimationGraphInstance instance(scene.failing);
        REQUIRE(instance.Initialize(scene.binding));
        scene.failing.FailOnAttempt(attempt);
        updated = instance.Update(step).IsOk();
        scene.failing.DisableFailure();
        failures += updated ? 0 : 1;
        // 실패한 갱신의 재생이 어디까지 갔든 다음 갱신이 이어진다.
        REQUIRE(instance.Update(step) && instance.Update(step));
        CHECK(scene.InPhase(0, 1) && scene.InPhase(2, 3));
        const Optional<AnimationSyncPoint> point = instance.SyncGroup(scene.N("Hands"));
        CHECK(point && point->IsUsable());
        CHECK(
            Near(scene.Travel(0).endSeconds - scene.Travel(0).startSeconds, 0.125, SyncTolerance));
    }

    CHECK(updated && failures > 0);
}

// 그룹에 맞추지 못한 갱신 뒤에는 앞 갱신이 지난 마커를 다시 보지 않는다.
TEST(AnimationGraphSyncMemory_AFailedUpdateForgetsThePassedMarkers) {
    SyncFailureScene scene;
    REQUIRE(scene.started);
    scene.Stop(2);
    scene.Stop(3);
    AnimationGraphInstance instance(scene.failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphStep step;
    // 한 바퀴를 넘으므로 갱신마다 두 마커를 모두 지난다.
    step.deltaSeconds = 1.0;
    REQUIRE(instance.Update(step));
    const Name feet = scene.N("Feet");
    auto point = instance.SyncGroup(feet);
    CHECK(point && point->HasPassed(scene.N("L")));
    // 실패할 때까지 그룹을 늘린다. 노드를 갱신하다가 실패해도, 그룹을 만들다가 실패해도 같다.
    // 마커가 없는 클립이라 새 그룹이 마커를 기억하느라 할당하지는 않는다. 그 할당은 Feet를 이미
    // 진행한 뒤에 일어난다.
    scene.board.plays[2].isActive = true;
    scene.board.plays[2].clip = scene.unmarked;
    bool failed = false;
    for (const StringView name : {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J"}) {
        scene.board.plays[2].sync.group = scene.N(name);
        scene.failing.FailFromAttempt(1);
        failed = !instance.Update(step).IsOk();
        scene.failing.DisableFailure();
        point = instance.SyncGroup(feet);
        REQUIRE(point);
        if (failed) {
            break;
        }

        CHECK(point->HasPassed(scene.N("L")));
    }

    CHECK(failed && point->passed.IsEmpty());
}

TEST(AnimationGraphSyncMemory_StopsAllocatingAtTheMost) {
    SyncFailureScene scene;
    REQUIRE(scene.started);
    AnimationGraphInstance instance(scene.failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    // 이끄는 재생이 바뀌면 기억한 클립의 마커까지 놓는다.
    const auto runs = [&]() noexcept {
        for (const float weight : {0.75f, 0.125f}) {
            scene.SetWeight(0, weight);
            if (!instance.Update(step)) {
                return false;
            }
        }

        for (const uint32 leaving : {0u, 1u}) {
            scene.Stop(leaving);
            const bool isUpdated = instance.Update(step).IsOk();
            scene.board.plays[leaving].isActive = true;
            if (!isUpdated || !instance.Update(step)) {
                return false;
            }
        }

        return true;
    };
    REQUIRE(runs());
    scene.failing.FailFromAttempt(1);
    CHECK(runs() && scene.failing.Attempts() == 0);
    scene.failing.DisableFailure();
}

// 그룹을 쓰지 않으면 그룹의 자리도 없다.
TEST(AnimationGraphSyncMemory_NothingIsAllocatedWithoutAGroup) {
    SyncFailureScene scene;
    REQUIRE(scene.started);
    for (SyncPlay& play : scene.board.plays) {
        play.sync = AnimationSyncSettings();
    }

    scene.Stop(2);
    scene.Stop(3);
    AnimationGraphInstance instance(scene.failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    scene.failing.FailFromAttempt(1);
    CHECK(instance.Update(step) && scene.failing.Attempts() == 0);
    scene.failing.DisableFailure();
}

// --- 무작위 ---

// 길이와 마커가 다른 걸음을 켜고 끄며 가중과 배율을 바꾼다. 반복하는 재생은 늘 같은 지점에 있고,
// 앞 갱신에도 있던 것은 있던 자리에서 이어 간다.
TEST(AnimationGraphSyncMemory_RandomStepsStayInPhase) {
    constexpr uint64 Scenes = 40;
    constexpr uint32 Updates = 200;
    constexpr double RandomTolerance = 1.0e-5;
    uint64 pairs = 0;
    for (uint64 seed = 1; seed <= Scenes; ++seed) {
        RandomStream random(seed);
        SyncScene scene;
        for (uint32 slot = 0; slot < SyncBoard::ClipCount; ++slot) {
            // 걸음이 둘이나 넷이고 두 발이 번갈아 있다.
            const uint32 seconds = 1 + random.NextUInt32Below(3);
            const uint32 count = random.NextBool() ? 2 : 4;
            const bool rightFirst = random.NextBool();
            MarkerAt markers[4];
            const float spacing = static_cast<float>(seconds) / static_cast<float>(count);
            for (uint32 index = 0; index < count; ++index) {
                markers[index].name = (index % 2 == 0) == rightFirst ? "R" : "L";
                markers[index].time =
                    (static_cast<float>(index) + random.NextFloatInRange(0.1f, 0.9f)) * spacing;
            }

            (void)scene.Join(
                slot, scene.AddMarked(1, seconds, Span<const MarkerAt>(markers, count)), 0.5f);
        }

        REQUIRE(scene.StartProbe());
        double ends[SyncBoard::ClipCount] = {};
        bool wasActive[SyncBoard::ClipCount] = {};
        for (uint32 update = 0; update < Updates; ++update) {
            for (uint32 slot = 0; slot < SyncBoard::ClipCount; ++slot) {
                SyncPlay& play = scene.board.plays[slot];
                play.isActive = random.NextUInt32Below(8) != 0;
                play.weight = static_cast<float>(random.NextUInt32Below(5)) * 0.25f;
                play.rate = random.NextFloatInRange(-2.0f, 3.0f);
                play.sync.role = static_cast<Role>(random.NextUInt32Below(3));
            }

            scene.Step(static_cast<double>(random.NextFloatInRange(0.0f, 0.4f)));
            for (uint32 slot = 0; slot < SyncBoard::ClipCount; ++slot) {
                const bool isActive = scene.board.plays[slot].isActive;
                if (isActive && wasActive[slot]) {
                    CHECK(Near(scene.Travel(slot).startSeconds, ends[slot], RandomTolerance));
                }

                for (uint32 other = 0; isActive && other < slot; ++other) {
                    if (scene.board.plays[other].isActive) {
                        ++pairs;
                        CHECK(scene.InPhase(slot, other, RandomTolerance));
                    }
                }

                wasActive[slot] = isActive;
                ends[slot] = scene.Travel(slot).endSeconds;
            }
        }
    }

    CHECK(pairs > Scenes * Updates);
}

} // namespace animation_graph_sync_memory_tests
