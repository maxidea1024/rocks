#include "AnimationGraphSyncTestScene.h"

#include <Base/InitializerList.h>

// 동기 그룹이 있는 지점과 순서가 맞지 않는 재생의
// 알림이다(Docs/Design/AnimationGraph 18.6, 18.8절).
namespace animation_graph_sync_point_tests {

using namespace animation_graph_play_test;
using Role = AnimationSyncRole;

struct PointScene : SyncScene {
    Optional<AnimationSyncPoint> Point(StringView group = "Feet") noexcept {
        return graph->SyncGroup(N(group));
    }

    // 지금 지점의 앞과 뒤에 있는 마커와 거기까지의 시간이다. 빈 글자는 마커가 없음이다.
    bool IsAt(StringView previous, float previousSeconds, StringView next,
              float nextSeconds) noexcept {
        const auto point = Point();
        const auto matches = [this](Name name, StringView expected) noexcept {
            return expected.IsEmpty() ? name.IsNone() : name == N(expected);
        };
        return point && point->usesMarkers && matches(point->previous, previous) &&
               matches(point->next, next) &&
               Near(point->previousSeconds, previousSeconds, PlayTolerance) &&
               Near(point->nextSeconds, nextSeconds, PlayTolerance);
    }

    // 마지막 갱신에서 지난 마커가 names뿐이다. 이름은 한 글자다.
    bool Passed(StringView names) noexcept {
        const auto point = Point();
        if (!point || point->passed.Size() != names.ByteCount()) {
            return false;
        }

        for (usize index = 0; index < names.ByteCount(); ++index) {
            if (!point->HasPassed(N(names.SliceBytes(index, 1)))) {
                return false;
            }
        }

        return true;
    }
};

TEST(AnimationGraphSyncPoint_FollowsTheLeaderAroundTheLoop) {
    PointScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    CHECK(!scene.Point());
    scene.Step(0.125);
    CHECK(scene.IsAt("R", -0.375f, "L", 0.125f) && scene.Passed(""));
    // 닿은 마커는 그 갱신이 지난 것이고, 다음 갱신은 다시 세지 않는다.
    scene.Step(0.125);
    CHECK(scene.IsAt("L", 0.0f, "R", 0.5f) && scene.Passed("L"));
    scene.Step(0.125);
    CHECK(scene.IsAt("L", -0.125f, "R", 0.375f) && scene.Passed(""));
    scene.Step(0.5);
    CHECK(scene.IsAt("R", -0.125f, "L", 0.375f) && scene.Passed("R"));
    // 끝은 다음 바퀴의 처음과 같은 지점이다.
    scene.Step(0.125);
    CHECK(scene.Travel(0).endSeconds == 1.0 && scene.IsAt("R", -0.25f, "L", 0.25f));
    // 한 갱신에 여러 번 지나도 이름은 하나씩이다.
    scene.Step(1.5);
    CHECK(scene.IsAt("L", -0.25f, "R", 0.25f) && scene.Passed("LR"));
    scene.Step(0.0);
    CHECK(scene.IsAt("L", -0.25f, "R", 0.25f) && scene.Passed(""));
    CHECK(!scene.Point("Hands") && !scene.graph->SyncGroup(Name()));
}

TEST(AnimationGraphSyncPoint_FollowsBackwards) {
    PointScene scene;
    SyncPlay& play = scene.Join(0, scene.Short(), 1.0f);
    play.seconds = 0.5f;
    play.rate = -1.0f;
    REQUIRE(scene.StartProbe());
    scene.Step(0.25);
    CHECK(scene.IsAt("L", 0.0f, "R", 0.5f) && scene.Passed("L"));
    scene.Step(0.125);
    CHECK(scene.IsAt("R", -0.375f, "L", 0.125f) && scene.Passed(""));
    scene.Step(0.5);
    CHECK(scene.IsAt("L", -0.375f, "R", 0.125f) && scene.Passed("R"));
}

// 한자리에 겹친 마커는 모두 지난다.
TEST(AnimationGraphSyncPoint_OverlappingMarkers) {
    constexpr MarkerAt Together[] = {{"L", 0.5f}, {"R", 0.5f}};
    PointScene scene;
    scene.Join(0, scene.AddMarked(1, 1, Together), 1.0f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.25);
    CHECK(scene.Passed(""));
    scene.Step(0.375);
    CHECK(scene.Passed("LR"));
}

// 이끌던 재생이 마커에 멈춘 뒤 따르던 재생이 이끌어도 그 마커를 한 번만 센다.
TEST(AnimationGraphSyncPoint_HandoverOnAMarkerCountsItOnce) {
    constexpr MarkerAt EndsOnLeft[] = {{"R", 0.5f}, {"L", 1.0f}};
    constexpr MarkerAt LeftFirstLater[] = {{"L", 0.3f}, {"R", 0.7f}};
    constexpr double Frame = 1.0 / 60.0;
    constexpr uint32 FramesToTheEnd = 64;
    constexpr uint32 FramesAfter = 8;
    for (const auto& follower :
         {Span<const MarkerAt>(LeftFirst), Span<const MarkerAt>(LeftFirstLater)}) {
        PointScene scene;
        scene.Join(0, scene.AddMarked(1, 1, EndsOnLeft), 0.75f).loop = false;
        scene.Join(1, scene.AddMarked(1, 1, follower), 0.25f);
        REQUIRE(scene.StartProbe());
        uint32 lefts = 0;
        const auto step = [&](uint32 frames) noexcept {
            for (uint32 frame = 0; frame < frames; ++frame) {
                scene.Step(Frame);
                lefts += scene.Passed("L") ? 1 : 0;
            }
        };
        step(FramesToTheEnd);
        CHECK(lefts == 1 && scene.IsAt("L", 0.0f, "", 0.0f));
        scene.Stop(0);
        step(FramesAfter);
        CHECK(lefts == 1);
    }
}

// 클립의 처음과 끝에 놓인 같은 발은 한 번만 지난다.
TEST(AnimationGraphSyncPoint_MarkersAtBothEnds) {
    constexpr MarkerAt Ends[] = {{"L", 0.0f}, {"R", 0.5f}, {"L", 1.0f}};
    for (const bool loop : {true, false}) {
        PointScene scene;
        scene.Join(0, scene.AddMarked(1, 1, Ends), 1.0f).loop = loop;
        REQUIRE(scene.StartProbe());
        scene.Step(0.5);
        CHECK(scene.IsAt("R", 0.0f, "L", 0.5f) && scene.Passed("R"));
        scene.Step(0.5);
        CHECK(scene.IsAt("L", 0.0f, loop ? "R" : "", loop ? 0.5f : 0.0f) && scene.Passed("L"));
        scene.Step(0.25);
        CHECK(scene.Passed(""));
        CHECK(!loop || scene.IsAt("L", -0.25f, "R", 0.25f));
    }
}

TEST(AnimationGraphSyncPoint_WithoutLoopTheEndsHaveNoMarker) {
    PointScene scene;
    scene.Join(0, scene.Short(), 1.0f).loop = false;
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    CHECK(scene.IsAt("", 0.0f, "L", 0.125f) && !scene.Point()->IsUsable());
    scene.Step(0.25);
    CHECK(scene.IsAt("L", -0.125f, "R", 0.375f) && scene.Point()->IsUsable());
    scene.Step(2.0);
    CHECK(scene.IsAt("R", -0.25f, "", 0.0f) && scene.Passed("R") && !scene.Point()->IsUsable());
    scene.Step(0.5);
    CHECK(scene.IsAt("R", -0.25f, "", 0.0f) && scene.Passed(""));
}

TEST(AnimationGraphSyncPoint_HasOnlyTheCommonNames) {
    constexpr MarkerAt LeftOnly[] = {{"L", 0.5f}};
    PointScene scene;
    scene.Join(0, scene.Short(), 0.75f);
    scene.Join(1, scene.AddMarked(1, 1, LeftOnly), 0.25f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.75);
    CHECK(scene.IsAt("L", -0.5f, "L", 0.5f) && scene.Passed("L"));
    // 거리가 같으면 앞의 것이고, 아니면 가까운 쪽이다.
    CHECK(scene.Point()->SecondsTo(scene.N("L")).ValueOr(0.0f) < 0.0f);
    CHECK(!scene.Point()->SecondsTo(scene.N("R")) && !scene.Point()->SecondsTo(Name()));
    scene.Step(0.125);
    CHECK(Near(scene.Point()->SecondsTo(scene.N("L")).ValueOr(0.0f), 0.375f, PlayTolerance));
}

TEST(AnimationGraphSyncPoint_ARatioHasNoMarkers) {
    PointScene scene;
    const uint32 walk = scene.Short();
    scene.Join(0, scene.Unmarked(1), 0.75f);
    scene.Join(1, walk, 0.25f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.5);
    const auto point = scene.Point();
    REQUIRE(point);
    CHECK(!point->usesMarkers && point->IsUsable() && point->passed.IsEmpty());
    CHECK(point->previous.IsNone() && point->next.IsNone());
    CHECK(!point->IsBetween(Name(), Name()) && !point->SecondsTo(Name()));
    // 마커로 이끌던 그룹이 비율로 바뀌면 앞의 마커가 남지 않는다.
    scene.SetWeight(1, 1.0f);
    scene.Step(0.5);
    REQUIRE(scene.Point() && scene.Point()->usesMarkers && !scene.Point()->passed.IsEmpty());
    scene.SetWeight(1, 0.25f);
    scene.Step(0.5);
    CHECK(scene.Point() && !scene.Point()->usesMarkers && scene.Point()->passed.IsEmpty() &&
          scene.Point()->previous.IsNone());
}

TEST(AnimationGraphSyncPoint_JumpsPassNothing) {
    PointScene scene;
    const uint32 shortClip = scene.Short();
    const uint32 longClip = scene.Long();
    scene.Join(0, shortClip, 1.0f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    // 새로 이끄는 재생이 0초에서 1.25초로 옮겨진다. 그 사이의 R은 지나지 않았다.
    scene.Stop(0);
    scene.Join(1, longClip, 1.0f);
    scene.Step(0.125);
    CHECK(scene.Went(1, 1.25, 1.375) && scene.IsAt("R", -0.875f, "L", 0.125f) && scene.Passed(""));
}

TEST(AnimationGraphSyncPoint_ABreakAndResetForget) {
    PointScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.25);
    REQUIRE(scene.Point());
    scene.Stop(0);
    scene.Step(0.125);
    CHECK(!scene.Point());
    scene.board.plays[0].isActive = true;
    scene.Step(0.125);
    REQUIRE(scene.Point());
    scene.graph->Reset();
    CHECK(!scene.Point());
}

TEST(AnimationGraphSyncPoint_BetweenCanIgnoreTheOrder) {
    PointScene scene;
    scene.Join(0, scene.Short(), 1.0f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.5);
    const auto point = scene.Point();
    REQUIRE(point);
    const Name left = scene.N("L");
    const Name right = scene.N("R");
    CHECK(point->IsBetween(left, right) && !point->IsBetween(right, left));
    CHECK(point->IsBetween(right, left, false) && !point->IsBetween(left, left, false));
}

// 블렌드가 이끌면 대표 표본의 클립으로 잰다.
TEST(AnimationGraphSyncPoint_ABlendUsesItsLeadingSample) {
    PointScene scene;
    const uint32 shortClip = scene.Short();
    const uint32 longClip = scene.Long();
    SyncPlay& blend = scene.Join(SyncBoard::BlendSlot, 0, 1.0f);
    blend.input = 1.0f;
    REQUIRE(scene.clips.AddSample(shortClip) && scene.clips.AddSample(longClip) &&
            scene.StartProbe());
    scene.Step(0.75);
    CHECK(scene.SampleWent(1, 0.0, 0.75));
    CHECK(scene.IsAt("R", -0.25f, "L", 0.75f) && scene.Passed("R"));
}

// --- 알림 ---

TEST(AnimationGraphSyncPoint_AnotherOrderWarnsOnce) {
    constexpr MarkerAt TwoLefts[] = {{"L", 0.5f}, {"L", 1.0f}, {"R", 1.5f}};
    PointScene scene;
    const uint32 shortClip = scene.Short();
    const uint32 other = scene.AddMarked(1, 2, TwoLefts);
    const uint32 unmarked = scene.Unmarked(1);
    scene.Join(0, shortClip, 0.75f);
    scene.Join(1, unmarked, 0.125f);
    REQUIRE(scene.StartProbe());
    // 마커가 없는 재생은 알리지 않는다.
    scene.Step(0.125);
    CHECK(scene.graph->SyncWarnings().IsEmpty());
    scene.Join(2, other, 0.25f);
    scene.Step(0.125);
    const Span<const AnimationSyncWarning> warnings = scene.graph->SyncWarnings();
    REQUIRE(warnings.Size() == 1);
    CHECK(warnings[0].group == scene.N("Feet"));
    CHECK(warnings[0].leader.blend == NoAnimationSyncBlend && warnings[0].leader.clip == shortClip);
    CHECK(warnings[0].follower.blend == NoAnimationSyncBlend && warnings[0].follower.clip == other);
    scene.Step(0.125);
    CHECK(scene.graph->SyncWarnings().IsEmpty());
    // 되돌려도 다시 알리지 않는다. 다른 그룹은 따로 알린다.
    scene.graph->Reset();
    scene.Step(0.125);
    CHECK(scene.graph->SyncWarnings().IsEmpty());
    scene.board.plays[0].sync.group = scene.N("Hands");
    scene.board.plays[2].sync.group = scene.N("Hands");
    scene.Step(0.125);
    CHECK(scene.graph->SyncWarnings().Size() == 1);
}

TEST(AnimationGraphSyncPoint_TheWarningNamesTheBlend) {
    constexpr MarkerAt TwoLefts[] = {{"L", 0.5f}, {"L", 1.0f}, {"R", 1.5f}};
    PointScene scene;
    const uint32 other = scene.AddMarked(1, 2, TwoLefts);
    const uint32 shortClip = scene.Short();
    scene.Join(0, other, 0.5f);
    scene.Join(SyncBoard::BlendSlot, 0, 1.0f, Role::AlwaysLead);
    REQUIRE(scene.clips.AddSample(shortClip) && scene.StartProbe());
    scene.Step(0.125);
    const Span<const AnimationSyncWarning> warnings = scene.graph->SyncWarnings();
    REQUIRE(warnings.Size() == 1);
    CHECK(warnings[0].leader.blend == 0 && warnings[0].leader.clip == shortClip);
    CHECK(warnings[0].follower.blend == NoAnimationSyncBlend && warnings[0].follower.clip == other);
}

} // namespace animation_graph_sync_point_tests
