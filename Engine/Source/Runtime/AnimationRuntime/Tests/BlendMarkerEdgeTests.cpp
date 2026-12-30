#include "BlendMarkerTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 동기 마커의 경계 시험이다(Docs/Design/AnimationBlend 6.2절): 반복하지 않는 재생의 끝, 반복 여부의
// 변경, 음수 배율, 겹친 마커, 마커가 없는 표본의 구간.
namespace rocks::test {
namespace blend_marker_edge_tests_file {

using namespace blend_player_fixture;

// 먼저 끝에 닿은 표본은 이끄는 표본이 되돌아온 만큼 더 머문 뒤 같은 지점에서 함께 움직인다.
TEST(BlendMarkers_OnceReturn) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    scene.Advance(0.25, 0.75, 1.0f, false);
    CHECK(TravelIs(scene.Of(0), 0.0, 0.75, 0) && TravelIs(scene.Of(1), 0.5, 2.0, 0));
    scene.Advance(0.25, 0.25, 1.0f, false);
    CHECK(scene.player.Position() == 1.0 && !scene.Of(1).travel.Moved());
    scene.Advance(0.25, 0.25, -1.0f, false);
    CHECK(TravelIs(scene.Of(0), 1.0, 0.75, 0) && !scene.Of(1).travel.Moved());
    scene.Advance(0.25, 0.25, -1.0f, false);
    CHECK(TravelIs(scene.Of(0), 0.75, 0.5, 0) && TravelIs(scene.Of(1), 2.0, 1.75, 0));
    scene.Advance(0.25, 0.25, -1.0f, false);
    CHECK(TravelIs(scene.Of(0), 0.5, 0.25, 0) && TravelIs(scene.Of(1), 1.75, 1.5, 0));

    // 끝에 머물던 표본이 이끌면 넘은 만큼은 버리고 자기 시간으로 바로 간다.
    scene.player.Reset();
    scene.Advance(0.25, 0.85, 1.0f, false);
    CHECK(TravelIs(scene.Of(1), 0.5, 2.0, 0));
    scene.Advance(0.75, 0.1, 1.0f, false);
    CHECK(scene.player.Position() == 1.0 && !scene.Of(0).travel.Moved());
    scene.Advance(0.75, 0.1, -1.0f, false);
    CHECK(TravelIs(scene.Of(1), 2.0, 1.9, 0) && TravelIs(scene.Of(0), 0.85, 0.8, 0));
}

// 반복 여부가 바뀌면 나머지는 자기 시간에서 가까운 같은 지점으로 간다.
TEST(BlendMarkers_LoopChangeTimes) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, FourSteps) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    scene.Advance(0.25, 0.9);
    REQUIRE(TravelIs(scene.Of(1), 0.0, 0.9, 0));
    // 마지막 구간의 0.6 지점은 네 걸음 클립에서 1.05초와 1.9초다.
    scene.Advance(0.25, 0.05, -1.0f, false);
    CHECK(TravelIs(scene.Of(0), 0.9, 0.85, 0) && TravelIs(scene.Of(1), 1.05, 0.95, 0));

    // 이끄는 표본이 함께 바뀌어도 시간이 이어진다.
    MarkerScene same;
    REQUIRE(same.AddMarked(1, 1, LeftFirst) && same.AddSample(0) && same.AddSample(0) &&
            same.Start());
    for (const bool loop : {false, true}) {
        same.player.Reset();
        same.Advance(0.0, 0.95, 1.0f, !loop);
        same.Advance(1.0, 0.0, 1.0f, loop);
        CHECK(TravelIs(same.Of(1), 0.95, 0.95, 0));
    }
}

// 새 표본은 클립의 끝과 처음을 이어 잰 가까운 지점으로 간다.
TEST(BlendMarkers_NearestAcrossSeam) {
    constexpr MarkerAt Early[] = {{"L", 0.02f}, {"R", 0.52f}};
    constexpr MarkerAt Late[] = {{"L", 0.9f}, {"R", 1.4f}, {"L", 1.9f}, {"R", 1.98f}};
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, Early) && scene.AddMarked(1, 2, Late) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.Start());
    scene.Advance(0.0, static_cast<double>(1.0f + 0.02f));
    scene.Advance(0.25, 0.0);
    CHECK(TravelIs(scene.Of(1), 1.9, 1.9, 0));
}

// 음수 배율이 이끌며 바퀴를 넘으면 마커가 없는 표본의 바퀴는 재생 위치를 따른다.
TEST(BlendMarkers_NegativeLaps) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddStill(1, 1) && scene.AddSample(0, -1.0f) &&
            scene.AddSample(1) && scene.Start());
    scene.Advance(0.25, 0.75);
    scene.Advance(0.25, 0.5);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.75, -1) && TravelIs(scene.Of(1), 0.75, 0.25, 1));

    // matchMarkerPhases: 네 걸음이 거꾸로 이끌면 두 걸음은 바퀴마다 두 번 돈다.
    MarkerScene whole;
    REQUIRE(whole.AddMarked(1, 2, FourSteps) && whole.AddMarked(1, 1, LeftFirst) &&
            whole.AddSample(0, -1.0f) && whole.AddSample(1) && whole.Start());
    whole.data.matchMarkerPhases = true;
    // 재생 위치의 속도는 0.75 ÷ 2 + 0.25다.
    constexpr double WholeSpeed = 0.625;
    whole.Advance(0.25, 0.25 / WholeSpeed);
    CHECK(TravelIs(whole.Of(0), 2.0, 1.5, 0) && TravelIs(whole.Of(1), 0.0, 0.5, -1));
    whole.Advance(0.25, 0.5 / WholeSpeed, -1.0f);
    CHECK(TravelIs(whole.Of(0), 1.5, 0.5, 1) && TravelIs(whole.Of(1), 0.5, 0.5, 1));

    // 두 걸음이 이끌면 뒤로 바퀴를 넘을 때 위치 1에서 다시 시작한 구간만 남는다.
    MarkerScene partial;
    REQUIRE(partial.AddMarked(1, 1, LeftFirst) && partial.AddMarked(1, 2, FourSteps) &&
            partial.AddSample(0, -1.0f) && partial.AddSample(1) && partial.Start());
    partial.data.matchMarkerPhases = true;
    constexpr double PartialSpeed = 0.875;
    partial.Advance(0.25, 0.25 / PartialSpeed);
    CHECK(TravelIs(partial.Of(0), 1.0, 0.75, 0) && TravelIs(partial.Of(1), 1.0, 0.75, 0));
    partial.Advance(0.25, 0.5 / PartialSpeed, -1.0f);
    CHECK(TravelIs(partial.Of(0), 0.75, 0.25, 1) && TravelIs(partial.Of(1), 0.0, 0.25, 0));
}

// 본별 가중만 남은 표본은 이끌지 않는다. 이끌 표본이 없으면 재생 위치로 간다.
TEST(BlendMarkers_BoneWeightOnly) {
    MarkerScene scene;
    AnimationBlendBoneSpeed speed;
    speed.bone = scene.N("child");
    speed.speed = 1.0f;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
            scene.AddStill(1, 1) && scene.AddSample(0) && scene.AddSample(1) &&
            scene.AddSample(2) && scene.data.boneSpeeds.TryPushBack(speed) && scene.Start());
    scene.Advance(0.25, 0.25);
    REQUIRE(TravelIs(scene.Of(1), 1.0, 1.5, 0));
    scene.Advance(2.0, 0.05);
    REQUIRE(scene.Of(1).weight == 0.0f);
    CHECK(TravelIs(scene.Of(2), 0.25, 0.3, 0) && TravelIs(scene.Of(1), 0.5, 0.6, 0));
}

// 클립의 처음과 끝은 이어진 거리로 견준다. 이름이 다른 마커는 같은 시간이어도 둘이다.
TEST(BlendMarkers_MergeRules) {
    constexpr MarkerAt Close[] = {{"L", 0.00005f}, {"R", 0.5f}, {"L", 0.99999f}};
    constexpr MarkerAt Apart[] = {{"L", 0.00008f}, {"R", 0.5f}, {"L", 0.99995f}};
    constexpr MarkerAt SameTime[] = {{"L", 0.5f}, {"R", 0.5f}};
    struct Case {
        Span<const MarkerAt> markers;
        uint32 count;
    };
    for (const Case& value : {Case{Close, 2}, Case{Apart, 3}, Case{SameTime, 2}}) {
        MarkerScene scene;
        REQUIRE(scene.AddMarked(1, 1, value.markers) && scene.AddSample(0) && scene.Start());
        REQUIRE(scene.data.markers.IsUsable());
        CHECK(scene.data.markers.tracks[0].count == value.count);
    }
}

// 무작위: 이끄는 표본이 그대로면 마커가 없는 표본의 구간도 bit까지 이어진다. 시간이 0이면 아무
// 표본도 움직이지 않는다. 반복 여부, 방향, SetPosition을 섞는다.
TEST(BlendMarkers_RandomUnmarked) {
    constexpr uint32 SampleCount = 5;
    constexpr uint32 RunCount = 60;
    constexpr uint32 FrameCount = 150;
    MathRandom random(CurrentSeed());
    for (uint32 run = 0; run < RunCount; ++run) {
        MarkerScene scene;
        for (uint32 clip = 0; clip < SampleCount; ++clip) {
            REQUIRE(scene.AddStill(30, 5 + static_cast<uint32>(random.Next() % 80)));
            const float length = scene.Clip(clip).playLength;
            // 짝수 표본에만 마커가 있다.
            if (clip % 2 == 0) {
                REQUIRE(scene.AddMarker(clip, "L",
                                        static_cast<float>(random.Range(0.05, 0.45)) * length) &&
                        scene.AddMarker(clip, "R",
                                        static_cast<float>(random.Range(0.55, 0.95)) * length));
            }

            REQUIRE(scene.AddSample(clip, static_cast<float>(random.Range(0.3, 2.0)) *
                                              (random.Next() % 3 == 0 ? -1.0f : 1.0f)));
        }

        scene.data.weightSpeed = 2.0f;
        scene.data.matchMarkerPhases = run % 4 == 3;
        REQUIRE(scene.Start() && scene.data.markers.IsUsable());
        double ends[SampleCount];
        const auto keepEnds = [&]() noexcept {
            for (double& end : ends) {
                end = -1.0;
            }

            for (const AnimationBlendSamplePlayback& playback : scene.player.Samples()) {
                ends[playback.sample] = playback.travel.endSeconds;
            }
        };
        const auto leaderOf = [&]() noexcept {
            for (const AnimationBlendSamplePlayback& playback : scene.player.Samples()) {
                if (playback.sample % 2 == 0 && playback.weight > ZeroAnimationBlendWeight) {
                    return playback.sample;
                }
            }

            return NoAnimationBlendSample;
        };

        keepEnds();
        uint32 leader = NoAnimationBlendSample;
        double input = 2.0;
        bool loop = true;
        for (uint32 frame = 0; frame < FrameCount; ++frame) {
            input = math::Clamp(input + random.Range(-0.25, 0.25), 0.0,
                                static_cast<double>(SampleCount - 1));
            loop = random.Next() % 100 == 0 ? !loop : loop;
            if (random.Next() % 50 == 0) {
                scene.player.SetPosition(scene.data, random.Range(0.0, 1.0));
                keepEnds();
            }

            const bool isStill = random.Next() % 5 == 0;
            scene.Advance(input, isStill ? 0.0 : random.Range(0.0, 0.3),
                          random.Next() % 3 == 0 ? -1.0f : 1.0f, loop);
            const uint32 next = leaderOf();
            const bool sameLeader = leader == NoAnimationBlendSample ||
                                    next == NoAnimationBlendSample || next == leader;
            for (const AnimationBlendSamplePlayback& playback : scene.player.Samples()) {
                CHECK(!isStill || !playback.travel.Moved());
                CHECK(playback.sample % 2 == 0 || !sameLeader || ends[playback.sample] < 0.0 ||
                      ends[playback.sample] == playback.travel.startSeconds);
            }

            leader = next;
            keepEnds();
        }
    }
}

} // namespace blend_marker_edge_tests_file
} // namespace rocks::test
