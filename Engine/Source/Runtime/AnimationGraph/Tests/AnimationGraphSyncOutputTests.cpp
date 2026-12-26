#include "AnimationGraphSyncTestScene.h"

#include <Base/InitializerList.h>

// 그룹에 든 재생이 내는 이벤트와 root motion, 블렌드의 그룹이다(Docs/Design/AnimationGraph 7.4,
// 18.3, 18.7절).
namespace animation_graph_sync_output_tests {

using namespace animation_graph_play_test;
using Role = AnimationSyncRole;

// --- 이벤트와 이동 ---

TEST(AnimationGraphSyncOutput_JumpsMakeNoEvents) {
    SyncScene scene;
    scene.Join(0, scene.Short(), 0.75f);
    scene.Join(1, scene.Long(), 0.25f);
    REQUIRE(scene.clips.AddEvent(1, 0.5f) && scene.clips.AddEvent(1, 1.125f) && scene.StartProbe());
    // 1번은 0초에서 1초로 옮겨진 뒤 1.25초로 간다. 0.5초의 이벤트는 나오지 않는다.
    CHECK(scene.UpdateEvents(0.125) == 1);
    CHECK(scene.graph->Events()[0].eventIndex == 1);
    // 그 뒤로 1번이 한 바퀴를 돌면 하나씩 나온다.
    usize count = 0;
    for (uint32 update = 0; update < 8; ++update) {
        count += scene.UpdateEvents(0.125);
    }

    CHECK(count == 2);
}

TEST(AnimationGraphSyncOutput_SmallerStepsMakeTheSameEvents) {
    for (const uint32 stepsPerSecond : {2u, 4u, 16u}) {
        SyncScene scene;
        scene.Join(0, scene.Short(), 0.75f);
        scene.Join(1, scene.Long(), 0.25f);
        REQUIRE(scene.clips.AddEvent(0, 0.375f) && scene.clips.AddEvent(1, 0.625f) &&
                scene.clips.AddEvent(1, 1.625f) && scene.StartProbe());
        usize count = 0;
        for (uint32 update = 0; update < stepsPerSecond * 4; ++update) {
            count += scene.UpdateEvents(1.0 / static_cast<double>(stepsPerSecond));
        }

        // 4초 동안 0번이 네 바퀴, 1번도 네 바퀴다.
        CHECK(count == 4 + 8);
    }
}

TEST(AnimationGraphSyncOutput_EventsKeepTheUpdateOrder) {
    // 이끄는 재생이 나중에 갱신돼도, 그룹이 없어도 순서가 같다.
    for (const bool isGrouped : {false, true}) {
        SyncScene scene;
        scene.Join(0, scene.Short(), 0.25f);
        scene.Join(1, scene.Long(), 0.75f);
        // 0번은 그룹에서 0.5초로 옮겨진다.
        REQUIRE(scene.clips.AddEvent(0, 0.0625f, 0.5f) && scene.clips.AddEvent(1, 0.0625f) &&
                scene.StartProbe());
        if (!isGrouped) {
            scene.board.plays[0].sync.method = AnimationSyncMethod::None;
        }

        REQUIRE(scene.UpdateEvents(0.125) == 2);
        CHECK(scene.graph->Events()[0].source == &scene.clips.Clip(0));
        CHECK(scene.graph->Events()[1].source == &scene.clips.Clip(1));
    }
}

TEST(AnimationGraphSyncOutput_JumpsDoNotMoveTheRoot) {
    SyncScene scene;
    REQUIRE(scene.clips.AddMover(1, 1, 8.0f) && scene.clips.AddMover(1, 2, 8.0f));
    scene.Join(0, 0, 0.5f);
    REQUIRE(scene.StartProbe());
    (void)scene.UpdateRootMotion(0.125);
    // 1번은 0.25초로 옮겨진 뒤 0.5초로 간다. 둘 다 8분의 1바퀴, 1cm다.
    scene.Join(1, 1, 0.5f);
    const Optional<Transform3f> moved = scene.UpdateRootMotion(0.125);
    CHECK(scene.Went(1, 0.25, 0.5));
    CHECK(moved && Near(moved->translation.x, 1.0f, PlayTolerance));
}

// --- 블렌드 ---

// 블렌드의 표본은 1초 걸음과 2초 걸음이다. 0번 재생은 2초 동안 네 걸음을 걷는다. 두 걸음에 1초라
// Short와 같은 초가 같은 지점이다.
struct BlendGroup : SyncScene {
    explicit BlendGroup(Role blendRole, bool isSample = false) noexcept {
        const uint32 shortClip = Short();
        const uint32 longClip = Long();
        Join(0, AddMarked(1, 2, FourSteps), 0.5f);
        SyncPlay& blend = Join(SyncBoard::BlendSlot, 0, 1.0f, blendRole);
        blend.isSample = isSample;
        started = clips.AddSample(shortClip) && clips.AddSample(longClip) && StartProbe();
        CHECK(started);
    }

    SyncPlay& Blend() noexcept {
        return board.plays[SyncBoard::BlendSlot];
    }

    bool started = false;
};

TEST(AnimationGraphSyncBlend_TheLeadingSampleLeads) {
    BlendGroup scene(Role::AlwaysLead);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.SampleWent(0, 0.0, 0.125) && scene.Went(0, 0.0, 0.125));
    // 이끄는 표본이 2초 걸음으로 바뀐다. 같은 지점(1.25초)에서 이어진다.
    scene.Blend().input = 1.0f;
    scene.Step(0.125);
    CHECK(scene.SampleWent(1, 1.25, 1.375) && scene.Went(0, 0.125, 0.1875));
}

TEST(AnimationGraphSyncBlend_FollowsWithAllItsSamples) {
    BlendGroup scene(Role::AlwaysFollow);
    REQUIRE(scene.started);
    scene.board.plays[0].seconds = 0.5f;
    scene.board.plays[0].rate = 2.0f;
    scene.Blend().input = 0.25f;
    scene.Step(0.125);
    // 0초에서 0.5초로 옮겨진 뒤 간다. 2초 표본의 같은 지점은 0초다.
    CHECK(scene.Went(0, 0.5, 0.75) && scene.SampleWent(0, 0.5, 0.75) &&
          scene.SampleWent(1, 0.0, 0.5));
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.75, 1.25) && scene.SampleWent(0, 0.75, 0.25, 1) &&
          scene.SampleWent(1, 0.5, 1.5));
}

TEST(AnimationGraphSyncBlend_WithoutMarkersItFollowsTheRatio) {
    constexpr MarkerAt TwoLefts[] = {{"L", 0.25f}, {"L", 0.5f}, {"R", 0.75f}};
    SyncScene scene;
    scene.Join(0, scene.AddMarked(1, 2, FourSteps), 0.5f);
    scene.Join(SyncBoard::BlendSlot, 0, 1.0f, Role::AlwaysFollow);
    // 두 표본의 순서가 서로 달라 블렌드 전체가 마커를 쓰지 않는다.
    const uint32 shortClip = scene.Short();
    const uint32 other = scene.AddMarked(1, 1, TwoLefts);
    REQUIRE(scene.clips.AddSample(shortClip) && scene.clips.AddSample(other) && scene.StartProbe());
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.0, 0.25));
    CHECK(Near(scene.board.blend->Player().Position(), 0.125, SyncTolerance));
}

// 길이 비율로 이끌어도 블렌드의 표본은 자기 시간에서 이어 간다.
TEST(AnimationGraphSyncBlend_TheLeadingSampleChangesWithoutAJump) {
    constexpr MarkerAt Early[] = {{"L", 0.1f}, {"R", 0.4f}};
    constexpr MarkerAt Other[] = {{"X", 0.5f}};
    SyncScene scene;
    const uint32 shortClip = scene.Short();
    const uint32 early = scene.AddMarked(1, 1, Early);
    scene.Join(0, scene.AddMarked(1, 2, Other), 0.5f);
    SyncPlay& blend = scene.Join(SyncBoard::BlendSlot, 0, 1.0f, Role::AlwaysLead);
    blend.seconds = 0.25f;
    blend.input = 0.375f;
    REQUIRE(scene.clips.AddSample(shortClip) && scene.clips.AddSample(early) && scene.StartProbe());
    scene.Step(0.0);
    CHECK(scene.SampleWent(0, 0.25, 0.25) && scene.SampleWent(1, 0.1, 0.1) &&
          scene.Went(0, 0.5, 0.5));
    // 이제 표본 1이 이끈다. 0.125초는 L에서 R까지의 12분의 5다.
    blend.input = 0.625f;
    scene.Step(0.125);
    CHECK(scene.SampleWent(1, 0.1, 0.225) && scene.SampleWent(0, 0.25, 0.25 + 0.5 * 5.0 / 12.0));
    CHECK(scene.Went(0, 0.2, 0.45));
}

TEST(AnimationGraphSyncBlend_ANewBlendContinuesTheGroup) {
    BlendGroup scene(Role::CanLead);
    REQUIRE(scene.started);
    scene.Stop(SyncBoard::BlendSlot);
    scene.Step(0.375);
    scene.Stop(0);
    scene.Join(SyncBoard::BlendSlot, 0, 1.0f);
    scene.Step(0.125);
    CHECK(scene.SampleWent(0, 0.375, 0.5));
}

TEST(AnimationGraphSyncBlend_ASampleLeads) {
    BlendGroup scene(Role::AlwaysLead, true);
    REQUIRE(scene.started);
    scene.Blend().seconds = 0.25f;
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.25, 0.25));
    scene.Blend().seconds = 0.5f;
    scene.Step(0.125);
    CHECK(scene.SampleWent(0, 0.25, 0.5) && scene.Went(0, 0.25, 0.5));
    // 뛰면 따라 뛴다.
    scene.Blend().advances = false;
    scene.Blend().seconds = 0.75f;
    scene.Step(0.125);
    CHECK(scene.SampleWent(0, 0.75, 0.75) && scene.Went(0, 0.75, 0.75));
}

} // namespace animation_graph_sync_output_tests
