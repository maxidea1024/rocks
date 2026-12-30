#include "AnimationGraphMachineTestScene.h"
#include "AnimationGraphRandomPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 무작위 재생이다(Docs/Design/AnimationGraph 17.7절).
namespace animation_graph_random_play_tests {

using namespace animation_graph_play_test;

inline constexpr uint32 HoldCount = 5;
inline constexpr uint32 OrderLength = 24;

// 섞지 않고 같은 비율로 고르는 원소 HoldCount개다.
struct EvenScene : RandomPlayScene {
    explicit EvenScene(bool shuffle = false, uint64 seed = 1) noexcept {
        RandomEntry entries[HoldCount];
        for (uint32 index = 0; index < HoldCount; ++index) {
            entries[index].clip = index;
        }

        RandomPlayOptions options;
        options.shuffle = shuffle;
        started = ready && AddHolds(HoldCount) && Build(entries, options, seed);
        CHECK(started);
    }

    // 다음 count개를 재생한 순서다.
    void Read(Span<uint32> order) noexcept {
        for (uint32& entry : order) {
            entry = PlayOne();
        }
    }

    bool started = false;
};

bool SameOrder(Span<const uint32> left, Span<const uint32> right) noexcept {
    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

TEST(AnimationGraphRandom_TheSeedDecidesTheOrder) {
    uint32 first[OrderLength] = {};
    uint32 same[OrderLength] = {};
    uint32 other[OrderLength] = {};
    EvenScene scene(false, 7);
    REQUIRE(scene.started);
    scene.Read(first);
    REQUIRE(scene.Restart(7));
    scene.Read(same);
    REQUIRE(scene.Restart(8));
    scene.Read(other);
    CHECK(SameOrder(first, same) && !SameOrder(first, other));
}

// 초기화해도 난수는 이어진다. 상태에 들어갈 때마다 같은 순서로 재생하지 않는다.
TEST(AnimationGraphRandom_ResetContinuesTheStream) {
    uint32 before[OrderLength] = {};
    uint32 after[OrderLength] = {};
    EvenScene scene;
    REQUIRE(scene.started);
    scene.Read(before);
    scene.graph->Reset();
    scene.Read(after);
    CHECK(!SameOrder(before, after));
}

// 한 그래프의 두 노드는 서로 다른 순서로 재생한다.
TEST(AnimationGraphRandom_NodesDiffer) {
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddHolds(HoldCount));
    RandomEntry entries[HoldCount];
    for (uint32 index = 0; index < HoldCount; ++index) {
        entries[index].clip = index;
    }

    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(1.0f / HoldCount / 2.0f));
    (void)PlayRandom(scene, entries);
    (void)PlayRandom(scene, entries);
    REQUIRE(scene.Start());
    uint32 different = 0;
    for (uint32 update = 0; update < OrderLength; ++update) {
        // 두 클립이 같으면 x가 간격의 배수다.
        const float steps = scene.Slide(0.5) / RandomPlayScene::Spacing;
        different += math::Abs(steps - math::Round(steps)) > 0.05f ? 1 : 0;
    }

    CHECK(different > 0);
}

TEST(AnimationGraphRandom_ChanceSplitsThePlays) {
    constexpr uint32 Plays = 2000;
    RandomEntry entries[4];
    const float chances[] = {1.0f, 0.0f, 3.0f, 0.0f};
    for (uint32 index = 0; index < 4; ++index) {
        entries[index].clip = index;
        entries[index].chance = chances[index];
    }

    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddHolds(4) && scene.Build(entries));
    uint32 counts[4] = {};
    for (uint32 play = 0; play < Plays; ++play) {
        const uint32 clip = scene.PlayOne();
        REQUIRE(clip < 4);
        ++counts[clip];
    }

    CHECK(counts[1] == 0 && counts[3] == 0);
    CHECK(Near(static_cast<float>(counts[2]) / Plays, 0.75f, 0.05f));
}

TEST(AnimationGraphRandom_ShufflePlaysEveryEntryOnce) {
    constexpr uint32 Rounds = 40;
    EvenScene scene(true);
    REQUIRE(scene.started);
    uint32 last = HoldCount;
    for (uint32 round = 0; round < Rounds; ++round) {
        uint32 order[HoldCount] = {};
        scene.Read(order);
        uint32 seen = 0;
        for (const uint32 entry : order) {
            REQUIRE(entry < HoldCount);
            seen |= 1u << entry;
        }

        CHECK(seen == (1u << HoldCount) - 1);
        // 앞 바퀴의 마지막 것이 바로 다시 나오지 않는다.
        CHECK(order[0] != last);
        last = order[HoldCount - 1];
    }
}

// shuffle은 비율을 보지 않는다.
TEST(AnimationGraphRandom_ShuffleIgnoresTheChance) {
    RandomEntry first;
    first.chance = 0.0f;
    RandomEntry second = first;
    second.clip = 1;
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddHolds(2) && scene.BuildPair(first, second));
    const uint32 played = scene.PlayOne();
    CHECK(scene.PlayOne() == 1 - played && scene.PlayOne() == played);
}

TEST(AnimationGraphRandom_LoopCounts) {
    constexpr uint32 Runs = 120;
    RandomEntry fixed;
    fixed.minLoops = 2;
    fixed.maxLoops = 2;
    RandomEntry varied;
    varied.clip = 1;
    varied.minLoops = 1;
    varied.maxLoops = 3;
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddHolds(2) && scene.BuildPair(fixed, varied));
    uint32 variedCounts[5] = {};
    uint32 current = scene.PlayOne();
    uint32 plays = 1;
    for (uint32 run = 0; run < Runs;) {
        const uint32 clip = scene.PlayOne();
        if (clip == current) {
            ++plays;
            REQUIRE(plays <= 4);
            continue;
        }

        if (current == 0) {
            CHECK(plays == 3);
        } else {
            ++variedCounts[plays];
        }

        current = clip;
        plays = 1;
        ++run;
    }

    CHECK(variedCounts[1] == 0);
    CHECK(variedCounts[2] > 0 && variedCounts[3] > 0 && variedCounts[4] > 0);
}

// --- 섞기 ---

// x가 0에서 8로 가는 1초 클립 하나를 두 원소로 넣었다. x로 재생 위치를 안다.
struct SlidePairScene : RandomPlayScene {
    explicit SlidePairScene(float blendSeconds, BlendEasing easing = BlendEasing::Linear,
                            float rate = 1.0f) noexcept {
        RandomEntry entry;
        entry.blendSeconds = blendSeconds;
        entry.easing = easing;
        entry.minRate = rate;
        entry.maxRate = rate;
        CHECK(ready && AddSlide(0.0f, 8.0f));
        started = BuildPair(entry, entry);
        CHECK(started);
    }

    bool started = false;
};

TEST(AnimationGraphRandom_BlendsNearTheEnd) {
    SlidePairScene scene(0.25f);
    REQUIRE(scene.started);
    CHECK(Near(scene.Slide(0.5), 4.0f, PlayTolerance));
    // 갱신하기 전에 0.5초 남았다.
    CHECK(Near(scene.Slide(0.25), 6.0f, PlayTolerance));
    // 7과 1을 반씩 섞는다.
    CHECK(Near(scene.Slide(0.125), 4.0f, PlayTolerance) && scene.BuffersAreFree());
    // 다 섞었다. 섞은 시간도 첫 재생이다.
    CHECK(Near(scene.Slide(0.125), 2.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.5), 6.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.125), 4.0f, PlayTolerance));
    // 다시 평가해도 같다.
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.X(), 4.0f, PlayTolerance) && scene.BuffersAreFree());
}

TEST(AnimationGraphRandom_BlendUsesTheEasing) {
    SlidePairScene scene(0.25f, BlendEasing::Cubic);
    REQUIRE(scene.started);
    (void)scene.Slide(0.5);
    (void)scene.Slide(0.25);
    // 6.5와 0.5를 섞는다.
    const float weight = EvaluateBlendEasing(BlendEasing::Cubic, 0.25f, nullptr);
    CHECK(!Near(weight, 0.25f, 0.01f));
    CHECK(Near(scene.Slide(0.0625), math::Lerp(6.5f, 0.5f, weight), PlayTolerance));
}

// 배율 2에 클립의 배율 2라 1초 클립이 0.25초에 끝난다.
TEST(AnimationGraphRandom_RemainingTimeUsesTheSpeed) {
    SlidePairScene scene(0.125f, BlendEasing::Linear, 2.0f);
    REQUIRE(scene.started);
    scene.clips.Clip(0).rateScale = 2.0f;
    CHECK(Near(scene.Slide(0.0625), 2.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.0625), 4.0f, PlayTolerance));
    // 0.125초 남았다. 6과 2를 반씩 섞는다.
    CHECK(Near(scene.Slide(0.0625), 4.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.0625), 4.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.0625), 4.0f, PlayTolerance));
}

TEST(AnimationGraphRandom_BlendsTheCurves) {
    RandomEntry first;
    first.blendSeconds = 0.25f;
    RandomEntry second = first;
    second.clip = 1;
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddHolds(2) && scene.clips.AddCurve(0, "Smile", 1.0f, 1.0f) &&
            scene.BuildPair(first, second));
    (void)scene.Slide(0.75);
    const float expected = scene.X() == 0.0f ? 0.75f : 0.25f;
    (void)scene.Slide(0.0625);
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), expected, PlayTolerance));
}

// 긴 프레임이 끝을 넘으면 그 갱신에 바꾼다.
TEST(AnimationGraphRandom_LongFrames) {
    SlidePairScene scene(0.25f);
    REQUIRE(scene.started);
    CHECK(Near(scene.Slide(0.5), 4.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.625), 5.0f, PlayTolerance));
    // 한 갱신에 한 번만 바꾼다.
    CHECK(Near(scene.Slide(2.25), 2.0f, PlayTolerance));
}

// 섞는 시간이 한 번 재생보다 길어도 앞의 재생을 모두 하고, 마지막 재생을 시작하며 섞는다.
TEST(AnimationGraphRandom_LongBlendsWaitForTheLastPlay) {
    RandomEntry entry;
    entry.minLoops = 1;
    entry.maxLoops = 1;
    entry.blendSeconds = 1.5f;
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f) && scene.BuildPair(entry, entry));
    for (const float x : {2.0f, 4.0f, 6.0f, 8.0f, 2.0f}) {
        CHECK(Near(scene.Slide(0.25), x, PlayTolerance));
    }

    // 4와 2를 1/6로, 6과 4를 1/3로 섞는다.
    CHECK(Near(scene.Slide(0.25), 4.0f - 2.0f / 6.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.25), 6.0f - 2.0f / 3.0f, PlayTolerance));
}

// 계산 오차로 끝을 조금 넘거나 조금 못 미쳐도 한 번 더 재생하지 않는다.
TEST(AnimationGraphRandom_RoundingDoesNotAddAPlay) {
    constexpr uint32 Rates = 64;
    constexpr uint32 Steps = 7;
    for (uint32 index = 0; index < Rates; ++index) {
        RandomEntry first;
        first.minRate = 0.7f + 0.013f * static_cast<float>(index);
        first.maxRate = first.minRate;
        RandomEntry second = first;
        second.clip = 1;
        RandomPlayScene scene;
        REQUIRE(scene.ready && scene.AddHolds(2) && scene.BuildPair(first, second));
        // Steps번에 거의 끝에 닿는다.
        const double delta = 1.0 / static_cast<double>(first.minRate) / Steps;
        const float start = scene.Slide(delta);
        for (uint32 step = 2; step < Steps; ++step) {
            CHECK(scene.Slide(delta) == start);
        }

        (void)scene.Slide(delta);
        CHECK(scene.Slide(delta) != start);
    }
}

TEST(AnimationGraphRandom_NegativeSpeedStartsAtTheEnd) {
    SlidePairScene scene(0.0f);
    REQUIRE(scene.started);
    scene.clips.Clip(0).rateScale = -1.0f;
    for (uint32 play = 0; play < 3; ++play) {
        for (const float x : {6.0f, 4.0f, 2.0f, 0.0f}) {
            CHECK(Near(scene.Slide(0.25), x, PlayTolerance));
        }
    }
}

TEST(AnimationGraphRandom_StoppedClipStays) {
    SlidePairScene scene(0.25f, BlendEasing::Linear, 0.0f);
    REQUIRE(scene.started);
    CHECK(scene.Slide(0.5) == 0.0f && scene.Slide(100.0) == 0.0f && scene.Slide(100.0) == 0.0f);
}

// 길이가 0인 클립은 갱신마다 다음 것으로 바뀐다. 시간이 흐르지 않으면 바뀌지 않는다.
TEST(AnimationGraphRandom_ClipsWithoutLength) {
    RandomEntry first;
    RandomEntry second;
    second.clip = 1;
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddHolds(2) && scene.BuildPair(first, second));
    scene.clips.Clip(0).playLength = 0.0f;
    scene.clips.Clip(1).playLength = 0.0f;
    float previous = scene.Slide(0.125);
    for (uint32 update = 0; update < 6; ++update) {
        CHECK(scene.Slide(0.0) == previous);
        const float next = scene.Slide(0.125);
        CHECK(next != previous);
        previous = next;
    }
}

// --- 같은 원소 ---

// 같은 원소가 이어지면 섞지 않고 배율만 새로 정한다.
TEST(AnimationGraphRandom_TheSameEntryKeepsPlaying) {
    RandomEntry entry;
    entry.blendSeconds = 0.25f;
    RandomPlayScene steady;
    REQUIRE(steady.ready && steady.AddSlide(0.0f, 8.0f) &&
            steady.Build(Span<const RandomEntry>(&entry, 1)));
    CHECK(Near(steady.Slide(0.75), 6.0f, PlayTolerance));
    CHECK(Near(steady.Slide(0.125), 7.0f, PlayTolerance));
    CHECK(Near(steady.Slide(0.25), 1.0f, PlayTolerance));

    constexpr float Delta = 1.0f / 32.0f;
    constexpr uint32 Updates = 400;
    constexpr float RateTolerance = 1.0e-3f;
    entry.minRate = 0.5f;
    entry.maxRate = 2.0f;
    entry.maxLoops = 1;
    RandomPlayScene varied;
    REQUIRE(varied.ready && varied.AddSlide(0.0f, 8.0f) &&
            varied.Build(Span<const RandomEntry>(&entry, 1)));
    float position = 0.0f;
    float rate = 0.0f;
    uint32 changes = 0;
    for (uint32 update = 0; update < Updates; ++update) {
        const float next = varied.Slide(Delta) / 8.0f;
        const float moved = next - position + (next < position ? 1.0f : 0.0f);
        const float nextRate = moved / Delta;
        CHECK(nextRate > 0.5f - RateTolerance && nextRate < 2.0f + RateTolerance);
        const bool changed = !Near(nextRate, rate, RateTolerance);
        // 끝을 넘을 때만 바뀐다.
        CHECK(!changed || update == 0 || position + rate * Delta > 1.0f - RateTolerance);
        changes += changed ? 1 : 0;
        position = next;
        rate = nextRate;
    }

    CHECK(changes > 3);
}

// --- 이벤트와 이동 ---

// 클립마다 늘 켜진 이벤트가 있고 0.6보다 가벼우면 거른다.
struct RandomEventScene : RandomPlayScene {
    explicit RandomEventScene(float blendSeconds) noexcept {
        RandomEntry first;
        first.blendSeconds = blendSeconds;
        RandomEntry second = first;
        second.clip = 1;
        CHECK(ready && AddHolds(2));
        for (uint32 clip = 0; clip < 2; ++clip) {
            CHECK(clips.AddEvent(clip, 0.0f, 1.0f));
            clips.Clip(clip).events[0].triggerWeightThreshold = 0.6f;
        }

        started = BuildPair(first, second);
        CHECK(started);
    }

    // 갱신에서 나온 이벤트가 clip의 것 하나인지다.
    bool OnlyFrom(uint32 clip, double seconds) noexcept {
        return UpdateEvents(seconds) == 1 &&
               graph->Events()[0].source == data->clips[clip].data.Get();
    }

    bool started = false;
};

TEST(AnimationGraphRandom_EventsUseTheBlendWeight) {
    RandomEventScene scene(0.5f);
    REQUIRE(scene.started);
    REQUIRE(scene.UpdateEvents(0.5) == 1 && scene.Evaluate());
    const uint32 first = scene.X() == 0.0f ? 0 : 1;
    CHECK(scene.graph->Events()[0].source == scene.data->clips[first].data.Get());
    CHECK(scene.OnlyFrom(first, 0.125));
    CHECK(scene.UpdateEvents(0.125) == 0);
    CHECK(scene.OnlyFrom(1 - first, 0.125));
    CHECK(scene.OnlyFrom(1 - first, 0.125));
}

// 섞기가 시작한 갱신에 끝나도 앞의 클립에 남은 이벤트를 낸다.
TEST(AnimationGraphRandom_FinishedClipStillSendsEvents) {
    for (const float blendSeconds : {0.0f, 0.25f}) {
        RandomPlayScene scene;
        RandomEntry entry;
        entry.blendSeconds = blendSeconds;
        REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.clips.AddEvent(0, 0.875f));
        scene.clips.Clip(0).events[0].triggerWeightThreshold = 0.9f;
        REQUIRE(scene.BuildPair(entry, entry));
        CHECK(scene.UpdateEvents(0.625) == 0);
        // 앞의 클립이 0.875를 지나 끝나고, 새 클립은 0.5초다.
        CHECK(scene.UpdateEvents(0.5) == 1);
        CHECK(scene.UpdateEvents(0.25) == 0);
    }
}

TEST(AnimationGraphRandom_RootMotionIsShared) {
    constexpr float MotionTolerance = 1.0e-3f;
    constexpr float Distances[] = {8.0f, 16.0f};
    for (const float blendSeconds : {0.0f, 0.5f}) {
        RandomPlayScene scene;
        RandomEntry first;
        first.blendSeconds = blendSeconds;
        RandomEntry second = first;
        second.clip = 1;
        REQUIRE(scene.ready && scene.clips.AddMover(1, 1, Distances[0]) &&
                scene.clips.AddMover(1, 1, Distances[1]) && scene.BuildPair(first, second));
        const auto move = [&](double seconds) noexcept {
            const Optional<Transform3f> moved = scene.UpdateRootMotion(seconds);
            return moved ? moved->translation.x : -1.0f;
        };
        const float start = move(0.5);
        const bool startsWithFirst = Near(start, Distances[0] * 0.5f, MotionTolerance);
        const float before = Distances[startsWithFirst ? 0 : 1];
        const float after = Distances[startsWithFirst ? 1 : 0];
        REQUIRE(Near(start, before * 0.5f, MotionTolerance));
        if (blendSeconds > 0.0f) {
            CHECK(Near(move(0.125), (before * 0.75f + after * 0.25f) * 0.125f, MotionTolerance));
        } else {
            // 바뀐 갱신은 새 클립의 이동만 쓴다.
            CHECK(Near(move(0.75), after * 0.75f, MotionTolerance));
        }
    }
}

// --- 자동 전이 ---

// A는 1초 클립 하나를 무작위 재생으로 되풀이한다. 끝날 때 B로 가는지다.
bool LeavesAtTheEnd(bool ignoreForAutomatic) noexcept {
    MachineScene scene;
    TransitionOptions transition;
    transition.seconds = 0.0f;
    const uint32 a = scene.Slider("A");
    const uint32 b = scene.Hold("B", 0.0f);
    (void)scene.machine.GoAtEnd(a, b, transition);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    const uint32 inputs[] = {2, 3};
    (void)scene.machine.Add(a, inputs);
    const RandomEntry entry;
    RandomPlayOptions options;
    options.ignoreForAutomatic = ignoreForAutomatic;
    (void)PlayRandom(scene, Span<const RandomEntry>(&entry, 1), options);
    (void)scene.PlayClip(1);
    if (!Must(scene.Start())) {
        return false;
    }

    (void)scene.Step(0.5);
    (void)scene.Step(0.5);
    CHECK(scene.IsIn("A"));
    (void)scene.Step(0.0625);
    return scene.IsIn("B");
}

TEST(AnimationGraphRandom_AutomaticTransitions) {
    CHECK(LeavesAtTheEnd(false));
    CHECK(!LeavesAtTheEnd(true));
}

// --- 잘못된 속성 ---

bool RandomLoadFails(Span<const RandomEntry> entries, bool shuffle = false) noexcept {
    RandomPlayScene scene;
    (void)Must(scene.ready && scene.AddHold(0.0f));
    RandomPlayOptions options;
    options.shuffle = shuffle;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)PlayRandom(scene, entries, options);
    const auto bound = scene.Bind(scene.Memory());
    return !bound && bound.Error() == ErrorCode::CorruptData;
}

template <typename Change>
bool RandomEntryFails(Change change) noexcept {
    RandomEntry entries[2];
    change(entries[1]);
    return RandomLoadFails(entries);
}

TEST(AnimationGraphRandom_BadPropertiesDoNotLoad) {
    CHECK(!RandomEntryFails([](RandomEntry&) noexcept {}));
    CHECK(RandomEntryFails([](RandomEntry& entry) noexcept { entry.chance = -1.0f; }));
    CHECK(RandomEntryFails([](RandomEntry& entry) noexcept { entry.minLoops = 1; }));
    CHECK(RandomEntryFails([](RandomEntry& entry) noexcept { entry.maxLoops = 10001; }));
    CHECK(RandomEntryFails([](RandomEntry& entry) noexcept { entry.minRate = -1.0f; }));
    CHECK(RandomEntryFails([](RandomEntry& entry) noexcept { entry.minRate = 2.0f; }));
    CHECK(RandomEntryFails([](RandomEntry& entry) noexcept {
        entry.maxRate = platform::PlatformMath::Infinity<float>();
    }));
    CHECK(RandomEntryFails([](RandomEntry& entry) noexcept { entry.blendSeconds = -0.5f; }));
    CHECK(RandomEntryFails([](RandomEntry& entry) noexcept { entry.clip = 9; }));
    CHECK(RandomLoadFails({}));
    const RandomEntry tooMany[33];
    CHECK(RandomLoadFails(tooMany));
    CHECK(!RandomLoadFails(Span<const RandomEntry>(tooMany, 32)));
    // 고를 수 있는 것이 없다. 섞을 때는 비율을 보지 않는다.
    RandomEntry never;
    never.chance = 0.0f;
    CHECK(RandomLoadFails(Span<const RandomEntry>(&never, 1)));
    CHECK(!RandomLoadFails(Span<const RandomEntry>(&never, 1), true));
}

// --- 할당 ---

TEST(AnimationGraphRandom_FailedEvaluationReturnsTheBuffers) {
    constexpr uint64 MaxRandomAttempts = 256;
    SlidePairScene scene(0.25f);
    REQUIRE(scene.started);
    NFailAllocator failing(scene.Memory());
    bool evaluated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxRandomAttempts && !evaluated; ++attempt) {
        failing.DisableFailure();
        AnimationGraphInstance instance(failing);
        REQUIRE(instance.Initialize(scene.binding));
        for (const double seconds : {0.75, 0.125}) {
            AnimationGraphStep step;
            step.deltaSeconds = seconds;
            REQUIRE(instance.Update(step));
        }

        failing.FailOnAttempt(attempt);
        const auto result = instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
        failing.DisableFailure();
        evaluated = result.IsOk();
        failures += evaluated ? 0 : 1;
        CHECK(evaluated || result.Error() == ErrorCode::OutOfMemory);
        CHECK(instance.Buffers().FreeCount() == instance.Buffers().Count());
        REQUIRE(instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
        CHECK(Near(scene.X(), 4.0f, PlayTolerance));
    }

    CHECK(evaluated && failures > 0);
}

// 진행하지 못한 갱신 뒤에 같은 재생을 두 번 세지 않는다.
TEST(AnimationGraphRandom_FailedUpdateCountsOnce) {
    constexpr double Delta = 0.375;
    RandomEntry entries[2];
    for (uint32 index = 0; index < 2; ++index) {
        entries[index].clip = index;
        entries[index].minLoops = 2;
        entries[index].maxLoops = 2;
    }

    // 무작위 재생 뒤에 갱신하는 슬롯이 처음 할당하다 실패해, 갱신했지만 진행하지 못한다.
    RandomPlayScene scene;
    REQUIRE(
        scene.ready && scene.AddHolds(2) && scene.AddHold(0.0f) &&
        scene.slotGroups.TryPushBack(AnimationSlotGroupMember{scene.N("Body"), scene.N("Group")}));
    RandomPlayOptions options;
    options.shuffle = true;
    const AnimationValueRef slotWeight = scene.Float("SlotWeight", 0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, slotWeight);
    (void)PlayRandom(scene, entries, options);
    (void)scene.t.Pose(AnimationSlotNodeKey, {4});
    scene.Properties<AnimationSlotNodeProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteText("slot", "Body"); });
    (void)scene.PlayClip(2);
    REQUIRE(scene.Start());
    NFailAllocator failing(scene.Memory());
    failing.DisableFailure();
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphStep step;
    step.deltaSeconds = Delta;
    const auto show = [&]() noexcept {
        CHECK(instance.SetParameters(scene.values.View()) && instance.Update(step) &&
              instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
        return scene.X();
    };
    const float first = show();
    CHECK(show() == first && show() == first);
    // 이제 1.125초다. 실패한 갱신은 이 바퀴를 한 번 센다.
    scene.Set(slotWeight, 0.5f);
    REQUIRE(instance.SetParameters(scene.values.View()));
    failing.FailFromAttempt(1);
    CHECK(!instance.Update(step));
    failing.DisableFailure();
    scene.Set(slotWeight, 0.0f);
    // 3초까지 같은 것을 재생한다.
    for (double seconds = 1.5; seconds <= 3.0; seconds += Delta) {
        CHECK(show() == first);
    }

    CHECK(show() != first);
}

// 처음 섞을 때도 할당하지 않는다. 한 갱신에 노드의 수보다 많은 재생이 있어도 같다.
TEST(AnimationGraphRandom_TheFirstBlendDoesNotAllocate) {
    constexpr uint32 States = 4;
    constexpr uint32 WarmUpdates = 4;
    constexpr uint32 Updates = 16;
    constexpr StringView Names[States] = {"S0", "S1", "S2", "S3"};
    MachineScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    TransitionOptions slow;
    slow.seconds = 1000.0f;
    uint32 inputs[States] = {};
    for (uint32 state = 0; state < States; ++state) {
        inputs[state] = scene.machine.State(Names[state]) + 2;
        if (state > 0) {
            (void)scene.machine.Go(state - 1, state, scene.always, slow);
        }
    }

    // 첫 갱신에 네 상태가 모두 보인다.
    MachineOptions options;
    options.maxTransitions = States - 1;
    options.skipFirstTransition = false;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.machine.Add(0, inputs, options);
    RandomEntry entry;
    entry.blendSeconds = 0.25f;
    const RandomEntry entries[] = {entry, entry};
    RandomPlayOptions play;
    play.shuffle = true;
    for (uint32 state = 0; state < States; ++state) {
        (void)PlayRandom(scene, entries, play);
    }

    REQUIRE(scene.Start());
    NFailAllocator failing(scene.Memory());
    failing.DisableFailure();
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding));
    for (uint32 update = 0; update < WarmUpdates; ++update) {
        REQUIRE(instance.Update(scene.NextStep(0.125)));
    }

    failing.FailFromAttempt(1);
    for (uint32 update = 0; update < Updates; ++update) {
        CHECK(instance.Update(scene.NextStep(0.125)));
    }

    CHECK(failing.Attempts() == 0);
    failing.DisableFailure();
}

TEST(AnimationGraphRandom_StopsAllocatingAfterAWhile) {
    SlidePairScene scene(0.25f);
    REQUIRE(scene.started);
    NFailAllocator failing(scene.Memory());
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding));
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    // 섞기가 몇 번 지나간다.
    const auto runs = [&]() noexcept {
        bool succeeded = true;
        for (uint32 update = 0; update < 32; ++update) {
            succeeded = succeeded && instance.Update(step) &&
                        instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
        }

        return succeeded;
    };
    REQUIRE(runs());
    failing.FailFromAttempt(1);
    CHECK(runs() && failing.Attempts() == 0);
    failing.DisableFailure();
}

} // namespace animation_graph_random_play_tests
