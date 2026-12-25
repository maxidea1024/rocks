#include "BlendPlayerTestSupport.h"

#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <AnimationRuntime/SyncMarkerCoordinate.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AB5 시험이다(Docs/Design/AnimationBlend 6.2, 8.2절): 동기 마커로 표본 맞추기.
namespace rocks::test {
namespace blend_marker_tests_file {

using namespace blend_player_fixture;

// 마커의 시간은 float로 저장한다.
constexpr double Tolerance = 1.0e-6;

struct MarkerAt {
    const char* name;
    float time;
};

struct MarkerScene : BlendPlayerScene {
    // numerator ÷ denominator의 역수(초) 클립에 markers를 놓는다.
    bool AddMarked(uint32 numerator, uint32 denominator, Span<const MarkerAt> markers) noexcept {
        if (!AddStill(numerator, denominator)) {
            return false;
        }

        for (const MarkerAt& marker : markers) {
            if (!AddMarker(data.clips.Size() - 1, marker.name, marker.time)) {
                return false;
            }
        }

        return true;
    }

    // 표본의 마지막 구간의 끝을 공통 순서의 자리로 잰 값이다. 0에서 period 사이다.
    double Phase(uint32 sample, bool loop = true) const noexcept {
        const uint32 clip = data.samples[sample].clip;
        const AnimationBlendMarkerTrack& track = data.markers.tracks[clip];
        SyncMarkerTimes times;
        times.seconds = data.markers.seconds.View().Slice(track.first, track.count);
        times.playLength = static_cast<double>(data.clips[clip].data->playLength);
        times.loop = loop;
        const double phase = SyncMarkerCoordinate(times, Of(sample).travel.endSeconds) +
                             static_cast<double>(track.phase);
        const double period = static_cast<double>(data.markers.period);
        return phase - math::Floor(phase / period) * period;
    }

    // 두 표본이 같은 마커 지점에 있다.
    bool InPhase(uint32 a, uint32 b, bool loop = true) const noexcept {
        const double period = static_cast<double>(data.markers.period);
        const double distance = math::Abs(Phase(a, loop) - Phase(b, loop));
        return math::Min(distance, period - distance) < 1.0e-6;
    }
};

bool TravelIs(const AnimationBlendSamplePlayback& playback, double start, double end,
              int32 loops) noexcept {
    return Near(playback.travel.startSeconds, start, Tolerance) &&
           Near(playback.travel.endSeconds, end, Tolerance) && playback.travel.loops == loops;
}

constexpr MarkerAt LeftFirst[] = {{"L", 0.25f}, {"R", 0.75f}};
constexpr MarkerAt RightFirst[] = {{"R", 0.5f}, {"L", 1.5f}};
constexpr MarkerAt FourSteps[] = {{"L", 0.25f}, {"R", 0.75f}, {"L", 1.25f}, {"R", 1.75f}};

// 순서: 시작점이 달라도, 되풀이한 것이어도 맞는다.
TEST(BlendMarkers_Order) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
            scene.AddMarked(1, 2, FourSteps) && scene.AddStill(1, 1) && scene.AddSample(1) &&
            scene.AddSample(0) && scene.AddSample(2) && scene.AddSample(3) && scene.Start());
    const AnimationBlendMarkers& markers = scene.data.markers;
    REQUIRE(markers.IsUsable() && markers.tracks.Size() == 4);
    CHECK(markers.period == 2 && markers.mismatchedSample == NoAnimationBlendSample);
    // 공통 순서는 첫 표본의 [R, L]이다.
    CHECK(markers.tracks[1].phase == 0 && markers.tracks[0].phase == 1 &&
          markers.tracks[2].phase == 1 && markers.tracks[2].count == 4);
    CHECK(markers.tracks[3].count == 0);
}

// 맞지 않는 순서는 첫 표본의 번호를 남기고 재생 위치로 맞춘다. 멈춘 표본은 보지 않는다.
TEST(BlendMarkers_Mismatch) {
    constexpr MarkerAt LeftOnly[] = {{"L", 0.5f}};
    constexpr MarkerAt ThreeSteps[] = {{"L", 0.1f}, {"R", 0.4f}, {"L", 0.7f}};
    constexpr MarkerAt Others[] = {{"A", 0.1f}, {"B", 0.4f}};
    for (const Span<const MarkerAt> wrong :
         {Span<const MarkerAt>(LeftOnly), Span<const MarkerAt>(ThreeSteps),
          Span<const MarkerAt>(Others)}) {
        MarkerScene scene;
        REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 1, wrong) &&
                scene.AddSample(0) && scene.AddSample(0) && scene.AddSample(1) && scene.Start());
        CHECK(!scene.data.markers.IsUsable() && scene.data.markers.mismatchedSample == 2 &&
              scene.data.markers.seconds.IsEmpty());
        scene.Advance(1.5, 0.25);
        CHECK(TravelIs(scene.Of(1), 0.0, 0.25, 0) && TravelIs(scene.Of(2), 0.0, 0.25, 0));

        // 한 장만 쓰는 표본의 순서는 상관없다.
        MarkerScene still;
        REQUIRE(still.AddMarked(1, 1, LeftFirst) && still.AddMarked(1, 1, wrong) &&
                still.AddFrame(1, 0.5f) && still.AddSample(0) && still.Start());
        CHECK(still.data.markers.IsUsable() && still.data.markers.tracks[1].count == 0);
    }

    // 마커가 없으면 쓰지 않는다.
    MarkerScene none;
    REQUIRE(none.AddStill(1, 1) && none.AddSample(0) && none.Start());
    CHECK(!none.data.markers.IsUsable() && none.data.markers.tracks.IsEmpty() &&
          none.data.markers.mismatchedSample == NoAnimationBlendSample);
}

// 이름이 같고 거의 같은 시간의 마커는 하나다. 클립의 처음과 끝도 같은 순간이다.
TEST(BlendMarkers_Merged) {
    constexpr MarkerAt Ends[] = {{"L", 0.0f}, {"R", 0.5f}, {"L", 1.0f}};
    constexpr MarkerAt Twice[] = {{"L", 0.25f}, {"L", 0.25005f}, {"R", 0.75f}, {"R", 0.75f}};
    constexpr MarkerAt Single[] = {{"S", 0.0f}, {"S", 1.0f}};
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, Ends) && scene.AddMarked(1, 1, Twice) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.Start());
    CHECK(scene.data.markers.IsUsable() && scene.data.markers.period == 2 &&
          scene.data.markers.tracks[0].count == 2 && scene.data.markers.tracks[1].count == 2);

    MarkerScene one;
    REQUIRE(one.AddMarked(1, 1, Single) && one.AddSample(0) && one.Start());
    CHECK(one.data.markers.period == 1 && one.data.markers.tracks[0].count == 1);
}

// 이끄는 표본은 자기 시간으로 가고 나머지는 같은 마커를 지나 같은 지점으로 간다.
TEST(BlendMarkers_Follow) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    // 첫 평가: 이끄는 표본은 0초에 있다. R(−0.25)과 L(0.25)의 한가운데이므로 둘째는 1초다.
    scene.Advance(0.25, 0.0);
    CHECK(TravelIs(scene.Of(0), 0.0, 0.0, 0) && TravelIs(scene.Of(1), 1.0, 1.0, 0));
    scene.Advance(0.25, 0.25);
    CHECK(TravelIs(scene.Of(0), 0.0, 0.25, 0) && TravelIs(scene.Of(1), 1.0, 1.5, 0));
    // L에서 R까지: 둘째는 클립의 끝을 넘는다.
    scene.Advance(0.25, 0.5);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.75, 0) && TravelIs(scene.Of(1), 1.5, 0.5, 1));
    // 이끄는 표본이 한 바퀴를 넘고 둘째는 두 바퀴를 넘는다.
    scene.Advance(0.25, 1.75);
    CHECK(TravelIs(scene.Of(0), 0.75, 0.5, 2) && TravelIs(scene.Of(1), 0.5, 0.0, 2));
    CHECK(Near(scene.player.Position(), 0.5, Tolerance));
    // 뒤로 간다.
    scene.Advance(0.25, 1.0, -1.0f);
    CHECK(TravelIs(scene.Of(0), 0.5, 0.5, -1) && TravelIs(scene.Of(1), 0.0, 0.0, -1));
}

// 이끄는 표본이 바뀌면 위치는 뛰지만 표본의 시간은 이어진다. 새 표본은 가까운 같은 지점으로 간다.
TEST(BlendMarkers_LeaderChange) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
            scene.AddMarked(1, 2, FourSteps) && scene.AddSample(0) && scene.AddSample(1) &&
            scene.AddSample(2) && scene.Start());
    scene.Advance(0.25, 0.25);
    REQUIRE(TravelIs(scene.Of(1), 1.0, 1.5, 0));
    // 둘째가 이끈다: 1.5초(위치 0.75)에서 0.25초 간다.
    scene.Advance(0.75, 0.25);
    CHECK(TravelIs(scene.Of(1), 1.5, 1.75, 0) && TravelIs(scene.Of(0), 0.25, 0.375, 0));
    CHECK(Near(scene.player.Position(), 0.875, Tolerance));
    // 셋째는 L과 R의 1/4 지점(0.375초, 1.375초) 가운데 위치 0.875(1.75초)에 가까운 곳으로 간다.
    scene.Advance(1.75, 0.0);
    CHECK(TravelIs(scene.Of(2), 1.375, 1.375, 0) && scene.Of(0).weight < 0.0f);
    // 셋째가 이끈 뒤의 위치는 셋째의 시간이다.
    CHECK(Near(scene.player.Position(), 0.6875, Tolerance));

    // 앞의 표본이 하나도 남지 않아도 지난 지점에서 이어진다.
    scene.Advance(0.0, 0.0);
    CHECK(TravelIs(scene.Of(0), 0.375, 0.375, 0) && scene.player.Samples().Size() == 1);
}

// 네 걸음이 두 걸음을 따라가면 이끄는 표본이 두 바퀴 돌 때 한 바퀴 돈다.
TEST(BlendMarkers_Repeats) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, FourSteps) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    int32 loops[2] = {};
    for (uint32 frame = 0; frame < 80; ++frame) {
        scene.Advance(0.25, 0.1);
        CHECK(scene.InPhase(0, 1));
        loops[0] += scene.Of(0).travel.loops;
        loops[1] += scene.Of(1).travel.loops;
    }

    // 8초다. 끝에 딱 닿으면 넘지 않으므로 하나 차이까지 맞다.
    CHECK(loops[0] >= 7 && loops[0] <= 8 && loops[1] >= 3 && loops[1] <= 4);
}

// 배율이 음수인 표본이 이끌면 자기 끝에서 처음으로 가고, 나머지도 뒤로 간다.
TEST(BlendMarkers_NegativeRate) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
            scene.AddStill(1, 1) && scene.AddSample(0, -1.0f) && scene.AddSample(1) &&
            scene.AddSample(2) && scene.Start());
    scene.Advance(0.25, 0.0);
    CHECK(TravelIs(scene.Of(0), 1.0, 1.0, 0) && TravelIs(scene.Of(1), 1.0, 1.0, 0));
    scene.Advance(0.25, 0.75);
    CHECK(TravelIs(scene.Of(0), 1.0, 0.25, 0) && TravelIs(scene.Of(1), 1.0, 1.5, -1));
    CHECK(Near(scene.player.Position(), 0.75, Tolerance));
    scene.Advance(0.25, 0.5);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.75, -1) && Near(scene.player.Position(), 0.25, Tolerance));
}

// 마커가 없는 표본은 이끄는 표본의 위치로 가고, 한 장만 쓰는 표본은 마커가 있어도 멈춰 있다.
TEST(BlendMarkers_UnmarkedAndFrozen) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddStill(1, 2) && scene.AddFrame(0, 0.5f) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    // 가중이 더 커도 마커가 없으면 이끌지 않는다.
    scene.Advance(1.75, 0.75);
    CHECK(TravelIs(scene.Of(1), 0.0, 0.75, 0) && TravelIs(scene.Of(2), 0.0, 1.5, 0));
    scene.Advance(1.75, 0.5);
    CHECK(TravelIs(scene.Of(1), 0.75, 0.25, 1) && TravelIs(scene.Of(2), 1.5, 0.5, 1));
    scene.Advance(0.75, 0.25);
    CHECK(TravelIs(scene.Of(0), 0.5, 0.5, 0) && !scene.Of(0).isMoving);

    // 마커가 있는 표본이 하나도 없으면 재생 위치로 가고, 돌아오면 그 위치에서 다시 맞춘다.
    scene.Advance(2.0, 0.5);
    CHECK(TravelIs(scene.Of(2), 1.0, 1.5, 0) && Near(scene.player.Position(), 0.75, Tolerance));
    scene.Advance(1.0, 0.125);
    CHECK(TravelIs(scene.Of(1), 0.75, 0.875, 0));
}

// 반복하지 않으면 클립의 처음에서 첫 마커까지, 마지막 마커에서 끝까지도 함께 간다.
TEST(BlendMarkers_Once) {
    constexpr MarkerAt Late[] = {{"L", 1.0f}, {"R", 1.5f}};
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, Late) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.Start());
    scene.Advance(0.25, 0.125, 1.0f, false);
    CHECK(TravelIs(scene.Of(0), 0.0, 0.125, 0) && TravelIs(scene.Of(1), 0.0, 0.5, 0));
    scene.Advance(0.25, 0.375, 1.0f, false);
    CHECK(TravelIs(scene.Of(0), 0.125, 0.5, 0) && TravelIs(scene.Of(1), 0.5, 1.25, 0));
    scene.Advance(0.25, 0.375, 1.0f, false);
    CHECK(TravelIs(scene.Of(0), 0.5, 0.875, 0) && TravelIs(scene.Of(1), 1.25, 1.75, 0));
    scene.Advance(0.25, 5.0, 1.0f, false);
    CHECK(scene.player.Position() == 1.0 && TravelIs(scene.Of(1), 1.75, 2.0, 0));
    scene.Advance(0.25, 5.0, 1.0f, false);
    CHECK(!scene.Of(0).travel.Moved() && !scene.Of(1).travel.Moved());
    scene.Advance(0.25, 5.0, -1.0f, false);
    CHECK(scene.player.Position() == 0.0 && TravelIs(scene.Of(1), 2.0, 0.0, 0));

    // 시작점이 다른 표본은 자기 끝에서 멈추고 처음으로 넘어가지 않는다.
    MarkerScene shifted;
    REQUIRE(shifted.AddMarked(1, 1, LeftFirst) && shifted.AddMarked(1, 2, RightFirst) &&
            shifted.AddSample(0) && shifted.AddSample(1) && shifted.Start());
    double last = 0.0;
    for (uint32 frame = 0; frame < 20; ++frame) {
        shifted.Advance(0.25, 0.1, 1.0f, false);
        const ClipTravel travel = shifted.Of(1).travel;
        CHECK(travel.loops == 0 && travel.endSeconds >= last && travel.endSeconds <= 2.0);
        last = travel.endSeconds;
    }
}

// 반복 여부가 바뀌면 이끄는 표본은 그대로 두고 나머지를 다시 맞춘다.
TEST(BlendMarkers_LoopChange) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, FourSteps) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    scene.Advance(0.25, 0.9);
    CHECK(scene.InPhase(0, 1));
    for (const bool loop : {false, true}) {
        const double before = scene.Of(0).travel.endSeconds;
        scene.Advance(0.25, 0.05, -1.0f, loop);
        CHECK(scene.Of(0).travel.startSeconds == before && scene.InPhase(0, 1, loop));
    }
}

// 같은 클립을 쓰는 두 표본은 각자의 상태를 갖는다. 배율이 음수인 쪽이 따라가면 앞으로 간다.
TEST(BlendMarkers_SameClip) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddSample(0) && scene.AddSample(0, -2.0f) &&
            scene.Start());
    scene.Advance(0.25, 0.25);
    CHECK(TravelIs(scene.Of(0), 0.0, 0.25, 0) && scene.InPhase(0, 1));
    scene.Advance(0.75, 0.125);
    CHECK(TravelIs(scene.Of(1), 0.25, 0.0, 0) && TravelIs(scene.Of(0), 0.25, 0.0, 0));
    CHECK(Near(scene.player.Position(), 1.0, Tolerance));
}

// 위치를 옮기면 이끄는 표본이 거기에 가고 나머지는 다시 맞춘다. 다음 진행이 거기에서 이어진다.
TEST(BlendMarkers_SetPosition) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
            scene.AddStill(1, 2) && scene.AddSample(0) && scene.AddSample(1) &&
            scene.AddSample(2) && scene.Start());
    scene.Advance(0.25, 0.25);
    scene.player.SetPosition(scene.data, 0.75);
    CHECK(scene.player.Position() == 0.75);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.75, 0) && TravelIs(scene.Of(1), 1.5, 0.5, 0));
    const double ends[] = {scene.Of(0).travel.endSeconds, scene.Of(1).travel.endSeconds};
    scene.Advance(0.25, 0.125);
    CHECK(scene.Of(0).travel.startSeconds == ends[0] && scene.Of(1).travel.startSeconds == ends[1]);
    CHECK(TravelIs(scene.Of(1), 0.5, 0.75, 0));
}

// 지난 마커의 수까지 맞춘다. 위치는 모든 표본의 속도로 가고 배율은 한 번만 곱한다.
TEST(BlendMarkers_MatchPhases) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 2, FourSteps) && scene.AddMarked(1, 1, LeftFirst) &&
            scene.AddSample(0, 2.0f) && scene.AddSample(1) && scene.Start());
    scene.data.matchMarkerPhases = true;
    // 속도는 0.75 × 2/2초 + 0.25 × 1/1초 = 1이다. 네 걸음이 이끌고 두 걸음이 두 바퀴 돈다.
    scene.Advance(0.25, 0.25);
    CHECK(Near(scene.player.Position(), 0.25, Tolerance));
    CHECK(TravelIs(scene.Of(0), 0.0, 0.5, 0) && TravelIs(scene.Of(1), 0.0, 0.5, 0));
    scene.Advance(0.25, 0.375);
    CHECK(TravelIs(scene.Of(0), 0.5, 1.25, 0) && TravelIs(scene.Of(1), 0.5, 0.25, 1));
    scene.Advance(0.25, 0.5);
    CHECK(TravelIs(scene.Of(0), 1.25, 0.25, 1) && TravelIs(scene.Of(1), 0.25, 0.25, 1));
    scene.Advance(0.25, 1.0, -1.0f);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.25, -1) && TravelIs(scene.Of(1), 0.25, 0.25, -2));

    // 두 걸음이 이끌면 네 걸음은 바퀴를 넘을 때 뛴다. 뛴 뒤의 구간만 남는다.
    scene.player.Reset();
    scene.Advance(0.75, 0.75);
    CHECK(TravelIs(scene.Of(1), 0.0, 0.75, 0) && TravelIs(scene.Of(0), 0.0, 0.75, 0));
    scene.Advance(0.75, 0.375);
    CHECK(TravelIs(scene.Of(1), 0.75, 0.125, 1) && TravelIs(scene.Of(0), 0.0, 0.125, 0));

    // 이끄는 표본이 바뀌면 그 표본으로 시작 시간을 다시 구한다.
    scene.player.SetPosition(scene.data, 0.75);
    CHECK(TravelIs(scene.Of(0), 0.125, 0.75, 0));
    scene.Advance(0.25, 0.0);
    CHECK(TravelIs(scene.Of(0), 1.5, 1.5, 0) && TravelIs(scene.Of(1), 0.5, 0.5, 0));

    // 반복하지 않으면 끝에서 멈춘다.
    scene.Advance(0.25, 9.0, 1.0f, false);
    CHECK(TravelIs(scene.Of(0), 1.5, 2.0, 0) && scene.Of(1).travel.loops == 0);
}

// 마커를 쓸 때의 root motion 합은 지나간 구간의 합이다.
TEST(BlendMarkers_RootMotion) {
    MarkerScene scene;
    REQUIRE(scene.AddMover(1, 1, 8.0f) && scene.AddMover(1, 2, 32.0f) &&
            scene.AddMarker(0, "L", 0.25f) && scene.AddMarker(0, "R", 0.75f) &&
            scene.AddMarker(1, "L", 0.5f) && scene.AddMarker(1, "R", 1.5f) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.Start());
    float total = 0.0f;
    for (uint32 frame = 0; frame < 90; ++frame) {
        scene.Advance(0.25, 1.0 / 30.0);
        REQUIRE(scene.RootMotion());
        total += scene.RootMotion()->translation.x;
    }

    // 3초 동안 이끄는 표본이 세 바퀴, 둘째도 세 바퀴 돈다.
    CHECK(Near(total, 3.0f * (0.75f * 8.0f + 0.25f * 32.0f), 0.01f));
}

// 무작위: 표본의 구간이 이어지고, 마커가 있는 표본은 늘 같은 지점에 있고, 마커를 하나씩 지난다.
TEST(BlendMarkers_Random) {
    constexpr uint32 SampleCount = 5;
    constexpr uint32 RunCount = 60;
    constexpr uint32 FrameCount = 120;
    constexpr const char* Names[] = {"L", "R", "Turn"};
    MathRandom random(CurrentSeed());
    for (uint32 run = 0; run < RunCount; ++run) {
        MarkerScene scene;
        const uint32 period = 1 + static_cast<uint32>(random.Next() % 3);
        for (uint32 clip = 0; clip < SampleCount; ++clip) {
            const uint32 frames = 10 + static_cast<uint32>(random.Next() % 80);
            REQUIRE(scene.AddStill(30, frames));
            const float length = scene.Clip(clip).playLength;
            const uint32 count = period * (1 + static_cast<uint32>(random.Next() % 3));
            const uint32 phase = static_cast<uint32>(random.Next() % period);
            for (uint32 marker = 0; marker < count; ++marker) {
                const float at =
                    (static_cast<float>(marker) + static_cast<float>(random.Range(0.1, 0.9))) /
                    static_cast<float>(count);
                REQUIRE(scene.AddMarker(clip, Names[(marker + phase) % period], at * length));
                // 마커마다 이벤트를 둔다.
                REQUIRE(scene.AddEvent(clip, at * length));
            }

            REQUIRE(scene.AddSample(clip, static_cast<float>(random.Range(0.3, 2.0)) *
                                              (random.Next() % 4 == 0 ? -1.0f : 1.0f)));
        }

        scene.data.weightSpeed = run % 2 == 0 ? 0.0f : 3.0f;
        scene.data.eventMode = AnimationBlendEventMode::AllSamples;
        REQUIRE(scene.Start());
        REQUIRE(scene.data.markers.IsUsable());
        Array<AnimationBlendEventHit> hits(scene.allocator);
        double ends[SampleCount];
        for (double& end : ends) {
            end = -1.0;
        }

        double input = 0.0;
        for (uint32 frame = 0; frame < FrameCount; ++frame) {
            input = math::Clamp(input + random.Range(-0.4, 0.4), 0.0,
                                static_cast<double>(SampleCount - 1));
            const float rate = random.Next() % 5 == 0 ? -1.0f : 1.0f;
            scene.Advance(input, random.Range(0.0, 0.3), rate);
            const Span<const AnimationBlendSamplePlayback> samples = scene.player.Samples();
            for (const AnimationBlendSamplePlayback& playback : samples) {
                CHECK(ends[playback.sample] < 0.0 ||
                      ends[playback.sample] == playback.travel.startSeconds);
                CHECK(scene.InPhase(samples[0].sample, playback.sample));
            }

            // 같은 진행에서 표본마다 지난 마커의 수가 같다. 마커에 딱 걸리는 반올림만 다르다.
            hits.Clear();
            REQUIRE(ExtractAnimationBlendEvents(scene.data, samples, hits));
            uint32 counts[SampleCount] = {};
            for (const AnimationBlendEventHit& hit : hits) {
                ++counts[hit.clip];
            }

            for (const AnimationBlendSamplePlayback& playback : samples) {
                CHECK(!playback.sendsEvents ||
                      counts[playback.sample] == counts[samples[0].sample]);
            }

            for (double& end : ends) {
                end = -1.0;
            }

            for (const AnimationBlendSamplePlayback& playback : samples) {
                ends[playback.sample] = playback.travel.endSeconds;
            }
        }
    }
}

// 아주 큰 시간과 배율에서도 값이 유한하고 클립 안이다. 진행은 할당하지 않는다.
TEST(BlendMarkers_ExtremesAndAllocation) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, FourSteps) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    scene.failing.FailFromAttempt(1);
    for (const bool phases : {false, true}) {
        scene.data.matchMarkerPhases = phases;
        scene.player.Reset();
        for (const double seconds : {1.0e6, 1.0e30, 1.0e300, 0.1}) {
            for (const float rate : {1.0f, -1.0f, 1.0e38f, -1.0e38f}) {
                for (const bool loop : {true, false}) {
                    scene.Advance(0.25, seconds, rate, loop);
                    CHECK(scene.player.Position() >= 0.0 && scene.player.Position() <= 1.0);
                    for (const uint32 sample : {0u, 1u}) {
                        const ClipTravel travel = scene.Of(sample).travel;
                        CHECK(travel.endSeconds >= 0.0 && travel.endSeconds <= 2.0);
                        CHECK(math::Abs(travel.loops) <= AnimationBlendMaxLoops);
                    }
                }
            }
        }
    }

    CHECK(scene.failing.Attempts() == 0);
}

} // namespace blend_marker_tests_file
} // namespace rocks::test
