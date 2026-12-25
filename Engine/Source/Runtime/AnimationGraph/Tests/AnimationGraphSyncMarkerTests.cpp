#include "AnimationGraphSyncTestScene.h"

// 이끄는 재생에 맞추는 두 방법, 마커와 길이 비율이다(Docs/Design/AnimationGraph 7.2, 18.4, 18.5절).
namespace animation_graph_sync_marker_tests {

using namespace animation_graph_play_test;
using Role = AnimationSyncRole;

// --- 마커 ---

TEST(AnimationGraphSyncMarkers_FollowsTheLeaderAroundTheLoop) {
    SyncScene scene;
    scene.Join(0, scene.Short(), 1.0f, Role::AlwaysLead);
    scene.Join(1, scene.Long(), 1.0f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.75);
    CHECK(scene.Went(0, 0.0, 0.75) && scene.Went(1, 1.0, 0.5, 1));
    scene.Step(0.5);
    CHECK(scene.Went(0, 0.75, 0.25, 1) && scene.Went(1, 0.5, 1.5));
    // 긴 갱신은 여러 바퀴를 간다.
    scene.Step(2.0);
    CHECK(scene.Went(0, 0.25, 0.25, 2) && scene.Went(1, 1.5, 1.5, 2));
    scene.Step(0.0);
    CHECK(scene.Went(0, 0.25, 0.25) && scene.Went(1, 1.5, 1.5));
}

TEST(AnimationGraphSyncMarkers_StaysInPhaseForALongTime) {
    constexpr MarkerAt Uneven[] = {{"L", 0.1f}, {"R", 0.8f}, {"L", 1.9f}, {"R", 2.2f}};
    SyncScene scene;
    scene.Join(0, scene.Short(), 0.5f);
    scene.Join(1, scene.Long(), 0.3f);
    scene.Join(2, scene.AddMarked(1, 3, Uneven), 0.2f);
    REQUIRE(scene.StartProbe());
    for (uint32 update = 0; update < 1000; ++update) {
        // 이끄는 재생을 돌아가며 바꾼다.
        for (uint32 slot = 0; slot < 3; ++slot) {
            scene.SetWeight(slot, slot == update / 7 % 3 ? 0.6f : 0.2f);
        }

        scene.Step(0.037);
        REQUIRE(scene.InPhase(0, 1) && scene.InPhase(0, 2));
    }
}

TEST(AnimationGraphSyncMarkers_NewcomersDoNotMoveTheRest) {
    // 가벼운 재생이 들어와 따른다.
    SyncScene scene;
    const uint32 shortClip = scene.Short();
    const uint32 longClip = scene.Long();
    scene.Join(0, shortClip, 0.75f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    scene.Join(1, longClip, 0.25f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.25) && scene.Went(1, 1.25, 1.5));

    // 무거운 재생은 들어오며 이끈다. 있던 재생의 지점에서 시작하므로 있던 것은 이어진다.
    scene.Join(2, longClip, 0.875f).rate = 2.0f;
    scene.Step(0.125);
    CHECK(scene.Went(2, 1.5, 1.75) && scene.Went(0, 0.25, 0.375) && scene.Went(1, 1.5, 1.75));
}

TEST(AnimationGraphSyncMarkers_OwnPositionMovesTheRest) {
    SyncScene scene;
    const uint32 shortClip = scene.Short();
    const uint32 longClip = scene.Long();
    scene.Join(0, shortClip, 0.25f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    SyncPlay& added = scene.Join(1, longClip, 0.75f);
    added.seconds = 0.5f;
    added.sync.startAtOwnPosition = true;
    scene.Step(0.125);
    CHECK(scene.Went(1, 0.5, 0.625) && scene.Went(0, 0.75, 0.8125));
    // 한 번 들어온 뒤에는 여느 재생과 같다.
    scene.SetWeight(0, 1.0f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.8125, 0.9375) && scene.Went(1, 0.625, 0.875));
}

TEST(AnimationGraphSyncMarkers_UsesOnlyTheCommonNames) {
    constexpr MarkerAt WithToe[] = {{"L", 0.25f}, {"T", 0.5f}, {"R", 0.75f}};
    constexpr MarkerAt LeftOnly[] = {{"L", 0.5f}};
    SyncScene scene;
    // 이끄는 재생에만 있는 이름은 쓰지 않는다.
    scene.Join(0, scene.AddMarked(1, 1, WithToe), 0.75f);
    scene.Join(1, scene.Long(), 0.25f);
    const uint32 left = scene.AddMarked(1, 1, LeftOnly);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 1.0, 1.25));
    // L만 남아도 있던 재생은 이어진다.
    scene.Join(2, left, 0.125f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.25) && scene.Went(1, 1.25, 1.5) && scene.Went(2, 0.375, 0.5));
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.25, 0.5) && scene.Went(1, 1.5, 2.0) && scene.Went(2, 0.5, 0.75));
    // R이 돌아와도 같다.
    scene.Stop(2);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.5, 0.625) && scene.Went(1, 2.0, 0.25, 1));
}

TEST(AnimationGraphSyncMarkers_AnotherOrderFollowsTheRatio) {
    constexpr MarkerAt TwoLefts[] = {{"L", 0.5f}, {"L", 1.0f}, {"R", 1.5f}};
    SyncScene scene;
    scene.Join(0, scene.Short(), 0.5f);
    scene.Join(1, scene.AddMarked(1, 2, TwoLefts), 0.25f);
    scene.Join(2, scene.Long(), 0.125f);
    // 마커가 없는 재생도 비율로 따른다.
    scene.Join(3, scene.Unmarked(4), 0.125f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(2, 1.0, 1.25));
    CHECK(scene.Went(1, 0.0, 0.25) && scene.Went(3, 0.0, 0.5));
}

TEST(AnimationGraphSyncMarkers_FollowsBackwards) {
    SyncScene scene;
    SyncPlay& leader = scene.Join(0, scene.Short(), 0.75f);
    leader.seconds = 0.5f;
    leader.rate = -1.0f;
    scene.Join(1, scene.Long(), 0.25f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.5, 0.375) && scene.Went(1, 0.0, 1.75, -1));
    scene.Step(0.5);
    CHECK(scene.Went(0, 0.375, 0.875, -1) && scene.Went(1, 1.75, 0.75));
}

TEST(AnimationGraphSyncMarkers_AFollowerWithoutLoopStaysAtTheEnd) {
    SyncScene scene;
    SyncPlay& leader = scene.Join(0, scene.Short(), 0.75f);
    leader.seconds = 0.25f;
    scene.Join(1, scene.Long(), 0.25f).loop = false;
    REQUIRE(scene.StartProbe());
    // 반복하지 않으면 첫 마커 앞의 반걸음이 한 걸음으로 늘어난다.
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.25, 0.375) && scene.Went(1, 0.0, 0.125));
    scene.Step(0.5);
    CHECK(scene.Went(0, 0.375, 0.875) && scene.Went(1, 0.125, 0.75));
    scene.Step(0.5);
    CHECK(scene.Went(0, 0.875, 0.375, 1) && scene.Went(1, 0.75, 1.625));
    scene.Step(0.5);
    CHECK(scene.Went(1, 1.625, 2.0));
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.875, 1.0) && scene.Went(1, 2.0, 2.0));
    // 거꾸로 가면 넘은 만큼을 되돌아온 뒤 움직인다.
    leader.rate = -1.0f;
    scene.Step(0.125);
    CHECK(scene.Went(0, 1.0, 0.875) && scene.Went(1, 2.0, 2.0));
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.875, 0.625) && scene.Went(1, 2.0, 1.875));
}

// 끝에 놓인 마커의 지점과 끝을 넘은 지점을 가른다.
TEST(AnimationGraphSyncMarkers_AMarkerAtTheEndHoldsAFollower) {
    constexpr MarkerAt LastAtEnd[] = {{"L", 0.5f}, {"R", 1.0f}};
    constexpr MarkerAt FirstAtStart[] = {{"L", 0.0f}, {"R", 0.5f}};
    {
        SyncScene scene;
        SyncPlay& leader = scene.Join(0, scene.Short(), 0.75f);
        leader.seconds = 0.25f;
        scene.Join(1, scene.AddMarked(1, 1, LastAtEnd), 0.25f).loop = false;
        REQUIRE(scene.StartProbe());
        scene.Step(0.25);
        CHECK(scene.Went(1, 0.5, 0.75));
        scene.Step(0.25);
        CHECK(scene.Went(1, 0.75, 1.0));
        for (uint32 update = 0; update < 3; ++update) {
            scene.Step(0.25);
            CHECK(scene.Went(1, 1.0, 1.0));
        }

        // 넘은 만큼을 되돌아온 뒤 움직인다.
        leader.rate = -1.0f;
        for (uint32 update = 0; update < 3; ++update) {
            scene.Step(0.25);
            CHECK(scene.Went(1, 1.0, 1.0));
        }

        scene.Step(0.25);
        CHECK(scene.Went(1, 1.0, 0.75));
    }

    SyncScene scene;
    SyncPlay& leader = scene.Join(0, scene.Short(), 0.75f);
    leader.seconds = 0.75f;
    leader.rate = -1.0f;
    SyncPlay& follower = scene.Join(1, scene.AddMarked(1, 1, FirstAtStart), 0.25f);
    follower.seconds = 0.5f;
    follower.loop = false;
    REQUIRE(scene.StartProbe());
    scene.Step(0.25);
    CHECK(scene.Went(1, 0.5, 0.25));
    scene.Step(0.25);
    CHECK(scene.Went(1, 0.25, 0.0));
    for (uint32 update = 0; update < 4; ++update) {
        scene.Step(0.25);
        CHECK(scene.Went(1, 0.0, 0.0));
    }
}

// --- 길이 비율 ---

TEST(AnimationGraphSyncRatio_FollowsTheLeader) {
    SyncScene scene;
    const uint32 one = scene.Unmarked(1);
    const uint32 two = scene.Unmarked(2);
    scene.Join(0, one, 0.75f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    // 옮긴 뒤 따라간다.
    scene.Join(1, two, 0.25f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.25) && scene.Went(1, 0.25, 0.5));
    scene.Step(1.0);
    CHECK(scene.Went(0, 0.25, 0.25, 1) && scene.Went(1, 0.5, 0.5, 1));
    // 2초 클립이 이끌면 1초에 반 바퀴다.
    scene.SetWeight(1, 1.0f);
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.25, 0.375) && scene.Went(1, 0.5, 0.75));
    scene.board.plays[1].rate = -1.0f;
    scene.Step(1.0);
    CHECK(scene.Went(0, 0.375, 0.875, -1) && scene.Went(1, 0.75, 1.75, -1));
}

TEST(AnimationGraphSyncRatio_AFollowerWithoutLoopStaysAtTheEnd) {
    SyncScene scene;
    SyncPlay& leader = scene.Join(0, scene.Unmarked(1), 0.75f);
    leader.seconds = 0.5f;
    scene.Join(1, scene.Unmarked(2), 0.25f).loop = false;
    REQUIRE(scene.StartProbe());
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.5, 0.75) && scene.Went(1, 1.0, 1.5));
    scene.Step(0.5);
    CHECK(scene.Went(0, 0.75, 0.25, 1) && scene.Went(1, 1.5, 2.0));
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.25, 0.5) && scene.Went(1, 2.0, 2.0));
    // 거꾸로 가면 넘은 만큼을 되돌아온다.
    leader.rate = -1.0f;
    scene.Step(0.75);
    CHECK(scene.Went(0, 0.5, 0.75, -1) && scene.Went(1, 2.0, 1.5));
}

TEST(AnimationGraphSyncRatio_ALeaderWithoutMarkersDecides) {
    SyncScene scene;
    scene.Join(0, scene.Unmarked(1), 0.5f);
    scene.Join(1, scene.Short(), 0.25f);
    scene.Join(2, scene.Long(), 0.25f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 0.0, 0.125) && scene.Went(2, 0.0, 0.25));
    // 마커가 있는 재생이 이끌면 마커로 돌아온다.
    scene.SetWeight(1, 1.0f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.25) && scene.Went(1, 0.125, 0.25) && scene.Went(2, 1.25, 1.5));
}

TEST(AnimationGraphSyncRatio_NoCommonNameMeansNoMarkers) {
    constexpr MarkerAt Hands[] = {{"X", 0.5f}, {"Y", 1.5f}};
    SyncScene scene;
    scene.Join(0, scene.Short(), 0.75f);
    scene.Join(1, scene.AddMarked(1, 2, Hands), 0.25f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 0.0, 0.25));
}

} // namespace animation_graph_sync_marker_tests
