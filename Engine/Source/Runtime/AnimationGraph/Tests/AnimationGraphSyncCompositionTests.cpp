#include "AnimationGraphSyncTestScene.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <Base/Compiler.h>

#include <TestSupport/NFailAllocator.h>

#include <Base/InitializerList.h>

// 블렌드 아웃하는 컴포지션이 동기 그룹을 이끄는 시험이다(Docs/Design/AnimationGraph 18.9절).
namespace animation_graph_sync_composition_tests {

using namespace animation_graph_play_test;

// 이끄는 재생의 비율을 견줄 때의 오차다. 컴포지션의 위치는 float다.
constexpr double PositionTolerance = 1.0e-5;

struct CompositionScene : SyncScene {
    using Data = SharedPtr<AnimationCompositionData>;

    static constexpr float Length = 8.0f;

    CompositionScene() noexcept : player(Memory()) {
    }

    // 클립 없이 마커만 있는 8초 컴포지션이다.
    Data Make(std::initializer_list<MarkerAt> markers, StringView slotGroup = "Group") noexcept {
        auto made = Data::TryMake(Memory(), Memory());
        if (!made) {
            platform::Fatal("Animation graph test composition was not made");
        }

        AnimationCompositionData& data = *made.Value();
        data.slotGroup = N(slotGroup);
        data.length = Length;
        data.syncGroup = N("Feet");
        AnimationCompositionSection section;
        section.name = N("Default");
        CHECK(data.sections.TryPushBack(section));
        for (const MarkerAt& at : markers) {
            ClipSyncMarker marker;
            marker.name = N(at.name);
            marker.time = at.time;
            CHECK(data.syncMarkers.TryPushBack(marker));
        }

        return Move(made.Value());
    }

    // seconds에서 재생한다.
    AnimationCompositionHandle Begin(const Data& data, float seconds) noexcept {
        auto binding = SharedPtr<AnimationCompositionBinding>::TryMake(Memory(), Memory());
        CHECK(binding);
        AnimationCompositionPlaySource source;
        source.data = data;
        source.binding = binding.Value();
        const auto played = player.Play(source);
        CHECK(played);
        if (!played) {
            return {};
        }

        CHECK(player.SetPosition(played.Value(), seconds, false));
        return played.Value();
    }

    // seconds까지 재생한 뒤 블렌드 아웃을 시작한다. 가중은 blendSeconds 동안 1에서 0으로 간다.
    AnimationCompositionHandle Leave(const Data& data, float seconds,
                                     float blendSeconds = 100.0f) noexcept {
        const AnimationCompositionHandle handle = Begin(data, seconds);
        AnimationCompositionPlayBlend blend;
        blend.time = blendSeconds;
        blend.easing = BlendEasing::Linear;
        CHECK(player.Stop(handle, Optional<AnimationCompositionPlayBlend>(blend)));
        return handle;
    }

    // 컴포지션과 그래프를 함께 진행한다.
    void Both(double seconds) noexcept {
        PlayerFrame(seconds);
        AnimationGraphStep step;
        step.deltaSeconds = seconds;
        step.compositions = &player;
        CHECK(Update(step));
    }

    void PlayerFrame(double seconds) noexcept {
        CHECK(player.BeginFrame(seconds, AnimationCompositionRootMotionScope::None));
        AnimationCompositionEvent event;
        while (player.NextImmediateEvent(event)) {
        }

        CHECK(player.EndFrame(ClipEventFilterContext(), random));
        AnimationCompositionNotice notice;
        while (player.NextNotice(notice)) {
        }
    }

    bool Goes(uint32 slot, double start, double end) const noexcept {
        return Near(Travel(slot).startSeconds, start, PositionTolerance) &&
               Near(Travel(slot).endSeconds, end, PositionTolerance);
    }

    AnimationCompositionPlayer player;
};

TEST(AnimationGraphSyncComposition_LeadsWhileBlendingOut) {
    CompositionScene scene;
    // 1초 걸음에서 L에서 x만큼 간 곳은 0.25 + x ÷ 2초다.
    scene.Join(0, scene.Short(), 0.75f);
    scene.Join(1, scene.Long(), 0.25f);
    scene.Join(2, scene.Unmarked(4), 0.125f);
    REQUIRE(scene.StartProbe());
    scene.Both(0.125);
    CHECK(scene.Goes(0, 0.0, 0.125) && scene.InPhase(0, 1));

    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}, {"L", 3.0f}}), 1.5f);
    scene.Both(0.25);
    // 1.5초에서 1.75초로 간다.
    CHECK(scene.Goes(0, 0.5, 0.625) && scene.InPhase(0, 1, PositionTolerance));
    // 마커가 없는 재생은 맞춘 재생의 비율을 따른다.
    CHECK(scene.Goes(2, 2.0, 2.5));
    const auto point = scene.graph->SyncGroup(scene.N("Feet"));
    CHECK(point && point->IsUsable() && point->IsBetween(scene.N("L"), scene.N("R"), true));
    scene.Both(0.5);
    CHECK(scene.Goes(0, 0.625, 0.875) && scene.InPhase(0, 1, PositionTolerance));

    // 마지막 마커를 지나면 각자의 빠르기로 이어 간다.
    scene.Both(0.875);
    const double before = scene.Travel(0).endSeconds;
    scene.Both(0.125);
    CHECK(scene.Goes(0, before, before + 0.125) && scene.InPhase(0, 1, PositionTolerance));
}

// 컴포지션이 이끌면 어느 재생도 이끈 것으로 보이지 않는다.
TEST(AnimationGraphSyncComposition_TraceShowsNoLeadingPlayback) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    AnimationGraphTrace trace(scene.Memory());
    scene.Both(0.125);
    REQUIRE(scene.graph->CollectTrace(trace) && trace.playbacks.Size() == 1);
    CHECK(trace.playbacks[0].leadsSync && !trace.playbacks[0].followsComposition);

    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}, {"L", 3.0f}}), 1.5f);
    scene.Both(0.25);
    REQUIRE(scene.graph->CollectTrace(trace) && trace.playbacks.Size() == 1);
    CHECK(!trace.playbacks[0].leadsSync && trace.playbacks[0].syncGroup == scene.N("Feet"));
    CHECK(trace.playbacks[0].usesMarkers && trace.playbacks[0].followsComposition);
}

// 컴포지션이 이끄는 그룹에서 혼자 가는 재생은 따르는 것으로 보이지 않는다. 그룹의 이름만으로는 둘을
// 가릴 수 없다.
TEST(AnimationGraphSyncComposition_TraceTellsWhatFollows) {
    CompositionScene scene;
    const uint32 clip = scene.Short();
    scene.Join(0, clip, 0.25f);
    scene.Join(1, clip, 0.75f, AnimationSyncRole::ExclusiveLead);
    REQUIRE(scene.StartProbe());
    scene.Both(0.125);
    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}, {"L", 3.0f}}), 1.5f);
    scene.Both(0.25);
    AnimationGraphTrace trace(scene.Memory());
    REQUIRE(scene.graph->CollectTrace(trace) && trace.playbacks.Size() == 2);
    uint32 following = 0;
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        CHECK(playback.syncGroup == scene.N("Feet") && !playback.leadsSync);
        CHECK(playback.followsComposition == Near(double{playback.weight}, 0.25, 1.0e-6));
        following += playback.followsComposition ? 1 : 0;
    }

    CHECK(following == 1);
}

#if ROCKS_WITH_EDITOR_DATA
// 컴포지션의 자리로 되돌아갈 재생은 옮길 수 없다. 혼자 가는 재생은 옮길 수 있다.
TEST(AnimationGraphSyncComposition_DebugMovesOnlyWhatDoesNotFollow) {
    const auto lead = [](CompositionScene& scene) noexcept {
        scene.Both(0.125);
        (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}, {"L", 3.0f}}), 1.5f);
        scene.Both(0.25);
    };
    const auto move = [](CompositionScene& scene) noexcept {
        return scene.graph->DebugSetPlaybackPosition(Name(), ContentHash(), 1, 0.25);
    };
    CompositionScene followed;
    followed.Join(0, followed.Short(), 1.0f);
    REQUIRE(followed.StartProbe());
    lead(followed);
    const auto refused = move(followed);
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
    followed.Both(0.125);
    CHECK(followed.Goes(0, 0.625, 0.6875));

    CompositionScene alone;
    const uint32 clip = alone.Short();
    alone.Join(0, clip, 0.25f);
    alone.Join(1, clip, 0.75f, AnimationSyncRole::ExclusiveLead);
    REQUIRE(alone.StartProbe());
    lead(alone);
    CHECK(alone.Goes(0, 0.5, 0.625) && alone.Goes(1, 0.125, 0.375));
    REQUIRE(move(alone));
    alone.Both(0.125);
    CHECK(alone.Goes(0, 0.625, 0.6875) && alone.Goes(1, 0.25, 0.375));
}
#endif

// 사라진 뒤에는 그 지점에서 이어 간다.
TEST(AnimationGraphSyncComposition_ContinuesAfterItEnds) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}, {"L", 3.0f}}), 1.5f, 0.5f);
    scene.Both(0.25);
    CHECK(scene.Goes(0, 0.5, 0.625));
    scene.Both(0.5);
    CHECK(scene.player.IsIdle() && scene.Goes(0, 0.625, 1.125 - 1.0));
}

// 사라지는 갱신에 새로 들어온 재생도 컴포지션이 있던 지점에서 시작한다.
TEST(AnimationGraphSyncComposition_ANewPlaybackContinuesFromIt) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    const uint32 longClip = scene.Long();
    REQUIRE(scene.StartProbe());
    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}, {"L", 3.0f}}), 1.5f, 0.5f);
    scene.Both(0.25);
    CHECK(scene.Goes(0, 0.5, 0.625));
    scene.Stop(0);
    scene.Join(1, longClip, 1.0f);
    scene.Both(0.5);
    // 2초 걸음에서 L에서 R까지의 4분의 3은 0.25초다.
    CHECK(scene.player.IsIdle() && scene.Goes(1, 0.25, 0.75));
}

// 시간이 흐르지 않은 갱신은 지점만 맞춘다.
TEST(AnimationGraphSyncComposition_StandsStillWithoutTime) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}}), 1.5f);
    scene.PlayerFrame(0.25);
    AnimationGraphStep step;
    step.compositions = &scene.player;
    REQUIRE(scene.Update(step));
    CHECK(scene.Goes(0, 0.625, 0.625) && !scene.Travel(0).Moved());
}

TEST(AnimationGraphSyncComposition_LeadsAPlaybackThatDoesNotLoop) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f).loop = false;
    REQUIRE(scene.StartProbe());
    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}}), 1.5f);
    scene.Both(0.25);
    CHECK(scene.Goes(0, 0.5, 0.625));
}

// 스스로 블렌드 아웃을 시작한 갱신은 시작하기 전에 간 만큼도 이끈다.
TEST(AnimationGraphSyncComposition_AutomaticBlendOut) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    const CompositionScene::Data data = scene.Make({{"L", 7.0f}, {"R", 8.0f}});
    data->blendOut.time = 0.25f;
    data->blendOut.easing = BlendEasing::Linear;
    (void)scene.Begin(data, 7.25f);
    scene.Both(0.25);
    CHECK(scene.Goes(0, 0.0, 0.25));
    // 7.75초부터 블렌드 아웃한다. L에서 0.5를 간 곳에서 0.875를 간 곳으로 간다.
    scene.Both(0.375);
    CHECK(scene.Goes(0, 0.5, 0.6875));
}

// 순서가 끊긴 자리에서는 이끌지 않고, 앞뒤의 걸음에서는 이끈다.
TEST(AnimationGraphSyncComposition_UsesTheStepsAroundThePosition) {
    struct Case {
        float position = 0.0f;
        bool leads = false;
        double start = 0.0;
        double end = 0.0;
    };

    // 1초와 2초 사이는 L과 L이라 걸음에 없다.
    const Case cases[] = {
        {0.25f, true, 0.375, 0.5}, {1.25f, false}, {2.25f, true, 0.375, 0.5},
        {3.0f, true, 0.75, 0.875}, {4.5f, false},
    };
    for (const Case& each : cases) {
        CompositionScene scene;
        scene.Join(0, scene.Short(), 1.0f);
        REQUIRE(scene.StartProbe());
        (void)scene.Leave(
            scene.Make(
                {{"L", 0.0f}, {"R", 1.0f}, {"L", 1.0f}, {"L", 2.0f}, {"R", 3.0f}, {"L", 4.0f}}),
            each.position);
        scene.Both(0.25);
        CHECK(each.leads ? scene.Goes(0, each.start, each.end) : scene.Goes(0, 0.0, 0.25));
    }
}

TEST(AnimationGraphSyncComposition_NeedsACommonMarker) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 0.75f);
    scene.Join(1, scene.Long(), 0.25f);
    REQUIRE(scene.StartProbe());
    (void)scene.Leave(scene.Make({{"X", 1.0f}, {"Y", 2.0f}}), 1.5f);
    scene.Both(0.125);
    // 컴포지션이 없는 것처럼 가중이 큰 재생이 이끈다.
    CHECK(scene.Goes(0, 0.0, 0.125) && scene.InPhase(0, 1));
}

// 이끌기만 하는 재생은 컴포지션이 이끄는 동안 그룹을 떠난다.
TEST(AnimationGraphSyncComposition_LeadersLeaveTheGroup) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f, AnimationSyncRole::ExclusiveLead);
    scene.Join(1, scene.Long(), 0.25f);
    scene.Join(2, scene.Short(), 1.0f);
    scene.SampleAt(2, 0.125f);
    REQUIRE(scene.StartProbe());
    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}}), 1.5f);
    scene.Both(0.25);
    CHECK(scene.Goes(0, 0.0, 0.25));
    CHECK(Near(scene.Travel(2).endSeconds, 0.125, SyncTolerance));
    // Long에서 L에서 x만큼 간 곳은 1.5 + x초다. 1.5초에서 1.75초로 가면 0.0초에서 0.25초다.
    const double end = scene.Travel(1).endSeconds;
    CHECK(Near(scene.PhaseOf(1, end), 0.75, PositionTolerance));

    // 컴포지션이 사라지면 옮겨지지 않고 있던 자리에서 다시 이끈다.
    CompositionScene ends;
    ends.Join(0, ends.Short(), 1.0f, AnimationSyncRole::ExclusiveLead);
    ends.Join(1, ends.Long(), 0.25f);
    REQUIRE(ends.StartProbe());
    (void)ends.Leave(ends.Make({{"L", 1.0f}, {"R", 2.0f}}), 1.5f, 0.5f);
    ends.Both(0.25);
    CHECK(ends.Goes(0, 0.0, 0.25) && !ends.InPhase(0, 1));
    ends.Both(0.5);
    CHECK(ends.player.IsIdle() && ends.Goes(0, 0.25, 0.75) && ends.InPhase(0, 1));

    // 따를 재생이 없으면 평소처럼 이끈다.
    CompositionScene alone;
    alone.Join(0, alone.Short(), 1.0f, AnimationSyncRole::ExclusiveLead);
    REQUIRE(alone.StartProbe());
    (void)alone.Leave(alone.Make({{"L", 1.0f}, {"R", 2.0f}}), 1.5f);
    alone.Both(0.25);
    CHECK(alone.Goes(0, 0.0, 0.25) && alone.graph->SyncGroup(alone.N("Feet")));
}

TEST(AnimationGraphSyncComposition_TheHeaviestLeads) {
    for (const bool isFirstHeavier : {false, true}) {
        CompositionScene scene;
        scene.Join(0, scene.Short(), 1.0f);
        REQUIRE(scene.StartProbe());
        // 첫째는 L에서 0.5, 둘째는 L에서 0.25를 간 곳에서 시작한다.
        (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}}, "First"), 1.5f,
                          isFirstHeavier ? 100.0f : 1.0f);
        (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}}, "Second"), 1.25f, 10.0f);
        scene.Both(0.25);
        CHECK(isFirstHeavier ? scene.Goes(0, 0.5, 0.625) : scene.Goes(0, 0.375, 0.5));
    }

    // 가중이 같으면 먼저 시작한 것이다.
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}}, "First"), 1.5f);
    (void)scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}}, "Second"), 1.25f);
    scene.Both(0.25);
    CHECK(scene.Goes(0, 0.5, 0.625));
}

// 다른 섹션으로 뛰면 뛴 거리는 가지 않는다.
TEST(AnimationGraphSyncComposition_FollowsAcrossSections) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    const CompositionScene::Data data =
        scene.Make({{"L", 1.0f}, {"R", 2.0f}, {"L", 4.25f}, {"R", 5.25f}});
    data->sections[0].nextSection = scene.N("Out");
    AnimationCompositionSection skipped;
    skipped.name = scene.N("Skipped");
    skipped.startTime = 2.0f;
    AnimationCompositionSection out;
    out.name = scene.N("Out");
    out.startTime = 4.0f;
    REQUIRE(data->sections.TryPushBack(skipped) && data->sections.TryPushBack(out));
    (void)scene.Leave(data, 1.25f);
    scene.Both(0.25);
    CHECK(scene.Goes(0, 0.375, 0.5));
    // 1.5초에서 2초로, 이어서 4초에서 4.125초로 간다. R과 다음 L 사이는 2.25초다. 끝난 곳은 R에서
    // 2.125 ÷ 2.25, 간 거리는 0.5 + 0.125 ÷ 2.25다.
    scene.Both(0.625);
    CHECK(scene.Goes(0, 0.75 + 3.5 / 9.0 * 0.5, 0.75 + 8.5 / 9.0 * 0.5 - 1.0) &&
          scene.Travel(0).loops == 1);
}

// 자기에게 이어지는 섹션은 끝과 처음의 구간을 더한다.
TEST(AnimationGraphSyncComposition_FollowsALoopingSection) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    const CompositionScene::Data data =
        scene.Make({{"L", 0.0f}, {"R", 1.0f}, {"L", 7.0f}, {"R", 8.0f}});
    data->sections[0].nextSection = data->sections[0].name;
    (void)scene.Leave(data, 7.5f);
    // 7.5초에서 8초로, 이어서 0초에서 0.5초로 간다.
    scene.Both(1.0);
    CHECK(scene.Goes(0, 0.0, 0.5) && scene.Travel(0).loops == 0);
}

// 거꾸로 가면 거꾸로 따르고, 멈추면 이끌지 않는다.
TEST(AnimationGraphSyncComposition_ReverseAndPause) {
    CompositionScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    const AnimationCompositionHandle handle =
        scene.Leave(scene.Make({{"L", 1.0f}, {"R", 2.0f}}), 1.75f);
    REQUIRE(scene.player.SetPlayRate(handle, -1.0f));
    scene.Both(0.25);
    CHECK(scene.Goes(0, 0.625, 0.5) && scene.Travel(0).loops == 0);
    REQUIRE(scene.player.SetPaused(handle, true));
    scene.Both(0.125);
    CHECK(scene.Goes(0, 0.5, 0.625));
}

// --- 할당 ---

// 노드가 실패시키는 할당기를 쓴다. 컴포지션은 0.25초를 가서 L에서 0.75를 간 곳에 있다.
struct CompositionFailureScene : CompositionScene {
    CompositionFailureScene() noexcept : failing(clips.allocator) {
        Join(0, Short(), 0.75f);
        Join(1, Long(), 0.25f);
        AddProbe();
        auto made = Bind(Memory());
        started = made.IsOk();
        CHECK(started);
        if (made) {
            binding = Move(made.Value());
        }

        (void)Leave(Make({{"L", 1.0f}, {"R", 2.0f}}), 1.5f);
        PlayerFrame(0.25);
        step.deltaSeconds = 0.25;
        step.compositions = &player;
    }

    bool Follows() noexcept {
        return Goes(0, 0.5, 0.625) && InPhase(0, 1, PositionTolerance);
    }

    NFailAllocator failing;
    AnimationGraphStep step;
    bool started = false;
};

TEST(AnimationGraphSyncComposition_AFailedUpdateIsMadeUpLater) {
    constexpr uint64 MaxAttempts = 256;
    CompositionFailureScene scene;
    REQUIRE(scene.started);
    bool updated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !updated; ++attempt) {
        scene.failing.DisableFailure();
        AnimationGraphInstance instance(scene.failing);
        REQUIRE(instance.Initialize(scene.binding));
        scene.failing.FailOnAttempt(attempt);
        updated = instance.Update(scene.step).IsOk();
        scene.failing.DisableFailure();
        failures += updated ? 0 : 1;
        REQUIRE(instance.Update(scene.step));
        CHECK(scene.Follows());
    }

    CHECK(updated && failures > 0);
}

TEST(AnimationGraphSyncComposition_StopsAllocating) {
    CompositionFailureScene scene;
    REQUIRE(scene.started);
    AnimationGraphInstance instance(scene.failing);
    REQUIRE(instance.Initialize(scene.binding) && instance.Update(scene.step));
    scene.failing.FailFromAttempt(1);
    CHECK(instance.Update(scene.step) && scene.failing.Attempts() == 0 && scene.Follows());
    scene.failing.DisableFailure();
}

} // namespace animation_graph_sync_composition_tests
