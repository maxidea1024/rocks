#include "BlendPlayerTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AB4 시험이다(Docs/Design/AnimationBlend 6.1, 6.3, 6.4, 8.2절): 재생 위치와 표본의 시간, 이벤트,
// root motion.
namespace rocks::test {
namespace blend_player_tests_file {

using namespace blend_player_fixture;

constexpr double Tolerance = 1.0e-9;
constexpr float MotionTolerance = 1.0e-3f;

bool TravelIs(const AnimationBlendSamplePlayback& playback, double start, double end,
              int32 loops) noexcept {
    return Near(playback.travel.startSeconds, start, Tolerance) &&
           Near(playback.travel.endSeconds, end, Tolerance) && playback.travel.loops == loops;
}

// 1초와 2초 클립을 반씩 섞으면 속도는 1과 0.5의 평균이다. 두 클립은 같은 위치에 있다.
TEST(BlendPlayer_SharedPosition) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 2) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.Start());
    CHECK(scene.player.Position() == 0.0 && scene.player.Samples().IsEmpty());
    scene.Advance(0.5, 0.0);
    CHECK(scene.player.Position() == 0.0 && scene.player.Samples().Size() == 2);
    CHECK(TravelIs(scene.Of(0), 0.0, 0.0, 0) && !scene.Of(0).travel.Moved());

    scene.Advance(0.5, 0.5);
    CHECK(Near(scene.player.Position(), 0.375, Tolerance));
    CHECK(TravelIs(scene.Of(0), 0.0, 0.375, 0) && TravelIs(scene.Of(1), 0.0, 0.75, 0));

    // 새로 나타난 표본도 지금 위치에서 이어진다.
    scene.Advance(0.0, 0.25);
    CHECK(TravelIs(scene.Of(0), 0.375, 0.625, 0) && scene.Of(1).weight < 0.0f);
    scene.Advance(1.0, 0.5);
    CHECK(TravelIs(scene.Of(1), 1.25, 1.75, 0) && scene.Of(0).weight < 0.0f);

    // 가중이 클수록 그 클립의 속도에 가깝다: 0.75 × 1 + 0.25 × 0.5.
    scene.player.SetPosition(scene.data, 0.0);
    scene.Advance(0.25, 0.1);
    CHECK(Near(scene.player.Position(), 0.0875, Tolerance));
}

TEST(BlendPlayer_RateScales) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1) && scene.AddSample(0, 2.0f) &&
            scene.AddSample(1, -1.0f) && scene.Start());
    scene.Clip(0).rateScale = 1.5f;

    // 음수 배율의 표본은 끝에서 처음으로 간다. 길이는 크기로 구한다.
    scene.Advance(1.0, 0.25);
    CHECK(Near(scene.player.Position(), 0.25, Tolerance));
    CHECK(TravelIs(scene.Of(1), 1.0, 0.75, 0));

    // 섞이면 속도는 (3 + 1) ÷ 2다. 바퀴의 부호는 표본의 방향이다.
    scene.Advance(0.5, 0.5);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.25, 1) && TravelIs(scene.Of(1), 0.75, 0.75, -1));

    // 재생 배율이 음수면 둘 다 뒤집힌다.
    scene.Advance(0.5, 0.25, -1.0f);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.75, -1) && TravelIs(scene.Of(1), 0.75, 0.25, 1));

    // 클립의 배율이 음수여도 뒤로 가고, 둘 다 음수면 앞으로 간다.
    BlendPlayerScene signs;
    REQUIRE(signs.AddStill(1, 1) && signs.AddSample(0) && signs.AddSample(0, -1.0f) &&
            signs.Start());
    signs.Clip(0).rateScale = -1.0f;
    signs.Advance(0.5, 0.25);
    CHECK(TravelIs(signs.Of(0), 1.0, 0.75, 0) && TravelIs(signs.Of(1), 0.0, 0.25, 0));
    signs.Advance(0.5, 1.0);
    CHECK(TravelIs(signs.Of(0), 0.75, 0.75, -1) && TravelIs(signs.Of(1), 0.25, 0.25, 1));

    // float로 곱하면 0이 되는 두 배율이다.
    BlendPlayerScene tiny;
    REQUIRE(tiny.AddStill(1, 1) && tiny.AddSample(0, 1.0e-30f) && tiny.Start());
    tiny.Clip(0).rateScale = 1.0e-30f;
    tiny.Advance(0.0, 1.0);
    CHECK(tiny.player.Position() > 0.0 && tiny.player.Position() < 1.0e-50);
}

// 재생이 끝날 때까지의 시간을 구하는 속도와, 끝을 넘은 횟수다.
TEST(BlendPlayer_PositionSpeedAndLoops) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 2) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.AddFrame(0, 0.5f) && scene.Start());
    CHECK(scene.player.PositionSpeed() == 0.0 && scene.player.PositionLoops() == 0 &&
          scene.player.Length(scene.data) == 0.0);
    scene.Advance(0.25, 0.0);
    CHECK(Near(scene.player.PositionSpeed(), 0.875, Tolerance));
    CHECK(Near(scene.player.Length(scene.data), 1.0 / 0.875, Tolerance));
    scene.Advance(1.0, 0.5, -2.0f);
    CHECK(Near(scene.player.PositionSpeed(), -1.0, Tolerance) &&
          scene.player.PositionLoops() == -1);
    // 길이는 재생 배율과 상관없다.
    CHECK(scene.player.Length(scene.data) == 2.0);
    scene.Advance(0.0, 2.0);
    CHECK(scene.player.PositionSpeed() == 1.0 && scene.player.PositionLoops() == 2);
    // 멈춘 표본만 있거나 위치를 정해 옮겼으면 스스로 가는 속도가 없다.
    scene.Advance(2.0, 0.25);
    CHECK(scene.player.PositionSpeed() == 0.0 && scene.player.PositionLoops() == 0);
    CHECK(!scene.player.HasMovingSample() && scene.player.Length(scene.data) == 0.0);
    scene.Advance(0.0, 0.25);
    CHECK(scene.player.HasMovingSample());
    scene.AdvanceTo(0.0, 0.5, true);
    CHECK(scene.player.PositionSpeed() == 0.0 && !scene.player.HasMovingSample());
    // 배율이 0이라 멈춘 것은 움직이는 표본이 있다.
    scene.Advance(0.0, 0.25, 0.0f);
    CHECK(scene.player.PositionSpeed() == 0.0 && scene.player.HasMovingSample() &&
          scene.player.Length(scene.data) == 1.0);

    // 마커를 쓰면 이끄는 표본의 속도다.
    BlendPlayerScene markers;
    REQUIRE(markers.AddStill(1, 1) && markers.AddStill(1, 2) && markers.AddMarker(0, "L", 0.25f) &&
            markers.AddMarker(0, "R", 0.75f) && markers.AddMarker(1, "L", 0.5f) &&
            markers.AddMarker(1, "R", 1.5f) && markers.AddSample(0) && markers.AddSample(1) &&
            markers.Start());
    markers.Advance(0.25, 0.125);
    CHECK(markers.player.PositionSpeed() == 1.0 && markers.player.HasMovingSample() &&
          markers.player.Length(markers.data) == 1.0);
    markers.Advance(0.75, 0.125);
    CHECK(markers.player.PositionSpeed() == 0.5 && markers.player.Length(markers.data) == 2.0);
}

TEST(BlendPlayer_Loops) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddSample(0) && scene.Start());
    // 끝에 딱 닿으면 끝에 남고, 다음 진행에서 넘어간다.
    scene.Advance(0.0, 1.0);
    CHECK(scene.player.Position() == 1.0 && TravelIs(scene.Of(0), 0.0, 1.0, 0));
    scene.Advance(0.0, 0.25);
    CHECK(TravelIs(scene.Of(0), 1.0, 0.25, 1));
    scene.Advance(0.0, 2.5);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.75, 2));
    scene.Advance(0.0, 2.25);
    CHECK(TravelIs(scene.Of(0), 0.75, 0.0, 3));
    scene.Advance(0.0, 1.25, -1.0f);
    CHECK(TravelIs(scene.Of(0), 0.0, 0.75, -2));

    // 바퀴 수에는 상한이 있고, 위치는 늘 0에서 1이다.
    for (const double seconds : {1.0e6, 1.0e30, 1.0e300}) {
        for (const float rate : {1.0f, -1.0f, 1.0e38f, -1.0e38f}) {
            scene.Advance(0.0, seconds, rate);
            CHECK(scene.player.Position() >= 0.0 && scene.player.Position() <= 1.0);
            CHECK(math::Abs(scene.Of(0).travel.loops) == MaxClipTravelLoops);
        }
    }
}

TEST(BlendPlayer_EndWithoutLoop) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1) && scene.AddSample(0) &&
            scene.AddSample(1, -1.0f) && scene.Start());
    scene.Advance(0.0, 0.75, 1.0f, false);
    scene.Advance(0.0, 0.75, 1.0f, false);
    CHECK(scene.player.Position() == 1.0 && TravelIs(scene.Of(0), 0.75, 1.0, 0));
    // 끝에 머무는 동안에도 입력을 따라간다.
    scene.Advance(1.0, 0.75, 1.0f, false);
    CHECK(scene.player.Position() == 1.0 && TravelIs(scene.Of(1), 0.0, 0.0, 0));
    scene.Advance(0.0, 5.0, -1.0f, false);
    CHECK(scene.player.Position() == 0.0 && TravelIs(scene.Of(0), 1.0, 0.0, 0));
    scene.Advance(0.0, 5.0, -1.0f, false);
    CHECK(!scene.Of(0).travel.Moved());
}

// 한 장을 쓰는 표본과 길이가 0인 클립은 멈춘 표본이고 길이 계산에서 빠진다.
TEST(BlendPlayer_FrozenSamples) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 2) && scene.AddStill(1, 1) && scene.AddFrame(1, 0.75f) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    scene.Clip(1).playLength = 0.0f;
    scene.Advance(0.75, 0.5);
    CHECK(Near(scene.player.Position(), 0.25, Tolerance));
    CHECK(!scene.Of(0).isMoving && TravelIs(scene.Of(0), 0.75, 0.75, 0));
    CHECK(scene.Of(1).isMoving && TravelIs(scene.Of(1), 0.0, 0.5, 0));
    scene.Advance(1.5, 0.5);
    CHECK(Near(scene.player.Position(), 0.5, Tolerance));
    CHECK(!scene.Of(2).isMoving && TravelIs(scene.Of(2), 0.0, 0.0, 0));

    // 움직이는 표본이 없으면 위치도 멈춘다. 시간과 배율의 곱이 무한대여도 같다.
    scene.Advance(0.0, 10.0);
    CHECK(Near(scene.player.Position(), 0.5, Tolerance));
    scene.Advance(0.0, 1.0e300, 1.0e38f);
    CHECK(Near(scene.player.Position(), 0.5, Tolerance));
}

// 재생을 멈춰도 입력의 완화와 가중의 완화는 계속한다.
TEST(BlendPlayer_StoppedKeepsSmoothing) {
    BlendPlayerScene scene;
    AnimationBlendAxis axis;
    axis.max = 1.0f;
    axis.smoothing = AnimationBlendSmoothing::Exponential;
    axis.smoothingTime = 0.25f;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.data.axes.TryPushBack(axis) && scene.Start());
    scene.Advance(0.0, 0.25);
    float last = 0.0f;
    for (uint32 frame = 0; frame < 20; ++frame) {
        scene.Advance(1.0, 0.1, 0.0f);
        const float weight = scene.Of(1).weight;
        CHECK(weight >= last && scene.player.Position() == 0.25);
        CHECK(scene.player.SmoothedInput().x > 0.0 && scene.player.SmoothedInput().x <= 1.0);
        last = weight;
    }

    CHECK(last > 0.99f);
    scene.player.Reset();
    CHECK(scene.player.Position() == 0.0 && scene.player.Samples().IsEmpty() &&
          scene.player.SmoothedInput().x == 0.0);
    // 다시 시작하면 완화하지 않은 입력이다.
    scene.Advance(1.0, 0.0);
    CHECK(scene.player.Samples().Size() == 1 && scene.Of(1).weight == 1.0f);
}

// 속도는 목표가 아니라 완화한 가중으로 구한다. Reset은 가중의 상태도 버린다.
TEST(BlendPlayer_SmoothedWeightsSetSpeed) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 2) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.Start());
    scene.data.weightSpeed = 1.0f;
    scene.data.weightEaseInOut = false;
    scene.Advance(0.0, 0.125);
    // 가중은 (0.875, 0.125)이고 속도는 0.875 + 0.125 ÷ 2다.
    scene.Advance(1.0, 0.125);
    CHECK(scene.Of(0).weight == 0.875f &&
          Near(scene.player.Position(), 0.125 + 0.125 * 0.9375, Tolerance));
    scene.player.Reset();
    scene.Advance(1.0, 0.125);
    CHECK(scene.player.Samples().Size() == 1 && scene.Of(1).weight == 1.0f);
}

// 완화한 입력이 뒤처진 만큼 재생을 빠르게 한다(5.3절).
TEST(BlendPlayer_RateAxis) {
    BlendPlayerScene scene;
    AnimationBlendAxis axis;
    axis.min = 1.0f;
    axis.max = 2.0f;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.data.axes.TryPushBack(axis));
    scene.data.samples[0].position.x = 1.0f;
    scene.data.samples[1].position.x = 2.0f;
    scene.data.rateAxis = AnimationBlendRateAxis::First;
    REQUIRE(scene.Start());
    scene.Advance(3.0, 0.5);
    CHECK(Near(scene.player.Position(), 0.75, Tolerance));
    scene.Advance(0.5, 0.25);
    CHECK(Near(scene.player.Position(), 0.875, Tolerance));
}

TEST(BlendPlayer_SetPosition) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 2) && scene.AddSample(0) &&
            scene.AddSample(1, -1.0f) && scene.AddFrame(0, 0.5f) && scene.AddEvent(0, 0.5f) &&
            scene.Start());
    // 진행하기 전에는 위치만 옮긴다.
    scene.player.SetPosition(scene.data, 0.25);
    CHECK(scene.player.Samples().IsEmpty());
    scene.Advance(0.25, 0.0);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.25, 0) && TravelIs(scene.Of(1), 1.5, 1.5, 0));
    scene.player.SetPosition(scene.data, 0.75);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.75, 0) && TravelIs(scene.Of(1), 1.5, 0.5, 0));

    Array<AnimationBlendEventHit> hits(scene.allocator);
    REQUIRE(ExtractAnimationBlendEvents(scene.data, scene.player.Samples(), hits));
    CHECK(hits.Size() == 1 && hits[0].clip == 0 && hits[0].event.eventIndex == 0);
    scene.player.SetPosition(scene.data, 7.0);
    CHECK(scene.player.Position() == 1.0);
    scene.player.SetPosition(scene.data, -7.0);
    CHECK(scene.player.Position() == 0.0 && TravelIs(scene.Of(0), 1.0, 0.0, 0));
    scene.Advance(1.75, 0.0);
    scene.player.SetPosition(scene.data, 0.5);
    CHECK(TravelIs(scene.Of(2), 0.5, 0.5, 0));
}

// 이벤트 번호를 순서대로 모은다.
bool Extract(const BlendPlayerScene& scene, Array<AnimationBlendEventHit>& hits) noexcept {
    hits.Clear();
    return ExtractAnimationBlendEvents(scene.data, scene.player.Samples(), hits).IsOk();
}

// 위치를 값으로 준다. 지나가면 가까운 쪽으로 간 구간이고, 아니면 움직임이 없다.
TEST(BlendPlayer_AdvanceTo) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 2) && scene.AddSample(0) &&
            scene.AddSample(1, -1.0f) && scene.Start());
    scene.AdvanceTo(0.5, 0.75, false);
    CHECK(scene.player.Position() == 0.75);
    CHECK(TravelIs(scene.Of(0), 0.75, 0.75, 0) && TravelIs(scene.Of(1), 0.5, 0.5, 0));

    scene.AdvanceTo(0.5, 0.5, true);
    CHECK(TravelIs(scene.Of(0), 0.75, 0.5, 0) && TravelIs(scene.Of(1), 0.5, 1.0, 0));
    scene.AdvanceTo(0.5, 0.875, true);
    scene.AdvanceTo(0.5, 0.125, true);
    CHECK(TravelIs(scene.Of(0), 0.875, 0.125, 1) && TravelIs(scene.Of(1), 0.25, 1.75, -1));
    scene.AdvanceTo(0.5, 0.875, true);
    CHECK(TravelIs(scene.Of(0), 0.125, 0.875, -1));
    scene.AdvanceTo(0.5, 0.125, true, false);
    CHECK(TravelIs(scene.Of(0), 0.875, 0.125, 0));

    // 범위 밖은 자른다. 반복에서 처음과 끝은 같은 자리다.
    scene.AdvanceTo(0.5, -1.0, true);
    CHECK(scene.player.Position() == 0.0);
    scene.AdvanceTo(0.5, 5.0, true);
    CHECK(scene.player.Position() == 1.0 && !scene.Of(0).travel.Moved());
    CHECK(TravelIs(scene.Of(1), 0.0, 0.0, 0));

    // 이어서 보통으로 진행할 수 있다.
    scene.AdvanceTo(0.0, 0.25, false);
    scene.Advance(0.0, 0.25);
    CHECK(TravelIs(scene.Of(0), 0.25, 0.5, 0));
}

TEST(BlendPlayer_EventModes) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1) && scene.AddEvent(0, 0.25f) &&
            scene.AddEvent(1, 0.25f) && scene.AddEvent(1, 0.5f) && scene.AddSample(0) &&
            scene.AddSample(1) && scene.AddFrame(1, 0.25f) && scene.Start());
    Array<AnimationBlendEventHit> hits(scene.allocator);

    scene.Advance(0.75, 0.5);
    REQUIRE(Extract(scene, hits));
    CHECK(hits.Size() == 2 && hits[0].clip == 1 && hits[1].clip == 1 &&
          hits[1].event.eventIndex == 1);

    scene.data.eventMode = AnimationBlendEventMode::AllSamples;
    scene.player.Reset();
    scene.Advance(0.75, 0.5);
    REQUIRE(Extract(scene, hits));
    CHECK(hits.Size() == 3 && hits[2].clip == 0);
    // 멈춘 표본은 내지 않는다.
    scene.player.Reset();
    scene.Advance(1.75, 0.5);
    REQUIRE(Extract(scene, hits));
    CHECK(hits.Size() == 2 && hits[0].clip == 1);

    scene.data.eventMode = AnimationBlendEventMode::None;
    scene.player.Reset();
    scene.Advance(0.75, 0.5);
    REQUIRE(Extract(scene, hits));
    CHECK(hits.IsEmpty());

    // 가장 큰 표본이 멈춘 표본이면 아무것도 내지 않는다.
    scene.data.eventMode = AnimationBlendEventMode::HighestWeight;
    scene.player.Reset();
    scene.Advance(1.75, 0.5);
    REQUIRE(Extract(scene, hits));
    CHECK(hits.IsEmpty());
}

// 같은 클립을 쓰는 두 표본이 같은 구간 이벤트에 걸리면 하나로, 순간 이벤트는 표본마다 낸다.
TEST(BlendPlayer_EventQueue) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddEvent(0, 0.25f) && scene.AddEvent(0, 0.25f, 0.5f) &&
            scene.AddSample(0) && scene.AddSample(0, 2.0f) && scene.Start());
    scene.data.eventMode = AnimationBlendEventMode::AllSamples;
    scene.Advance(0.25, 0.4);
    Array<AnimationBlendEventHit> hits(scene.allocator);
    REQUIRE(Extract(scene, hits));
    CHECK(hits.Size() == 4);
    Array<QueuedClipEvent> queue(scene.allocator);
    RandomStream random(1);
    ClipEventFilterContext context;
    REQUIRE(QueueAnimationBlendEvents(scene.data, hits.View(), context, random, queue));
    REQUIRE(queue.Size() == 3);
    CHECK(queue[0].source == scene.data.clips[0].data.Get() && !queue[0].isState);
    CHECK(queue[1].isState && queue[1].eventIndex == 1 && !queue[2].isState);

    // 거르는 가중은 표본이 아니라 재생 전체의 것이다. 표본의 가중 0.25와 0.75는 보지 않는다.
    queue.Clear();
    scene.Clip(0).events[0].triggerWeightThreshold = 0.9f;
    REQUIRE(QueueAnimationBlendEvents(scene.data, hits.View(), context, random, queue));
    CHECK(queue.Size() == 3);
    queue.Clear();
    context.instanceWeight = 0.8f;
    REQUIRE(QueueAnimationBlendEvents(scene.data, hits.View(), context, random, queue));
    CHECK(queue.Size() == 1 && queue[0].isState);
}

// 프레임마다 이벤트가 하나씩 있는 클립을 여러 프레임 속도로 재생하면 이벤트가 빠지거나 겹치지 않고
// 번호가 하나씩 는다.
TEST(BlendPlayer_EventsAreContinuous) {
    constexpr uint32 EventCount = 60;
    constexpr uint32 FrameCount = 600;
    struct Case {
        double deltaSeconds;
        float playRate;
        // 클립의 길이는 lengthFrames ÷ 30초다. 30의 배수가 아니면 이진수로 딱 떨어지지 않는다.
        uint32 lengthFrames = 30;
        float rateScale = 1.0f;
    };

    for (const Case& run : {Case{1.0 / 60.0, 1.0f}, Case{1.0 / 60.0, -1.0f}, Case{1.0 / 30.0, 1.0f},
                            Case{1.0 / 144.0, 0.7f}, Case{0.37, 1.0f}, Case{2.3, -1.0f},
                            Case{1.0 / 60.0, 1.0f, 37}, Case{1.0 / 60.0, 1.0f, 37, -1.0f},
                            Case{1.0 / 60.0, -1.0f, 23, -0.7f}, Case{0.21, 1.0f, 7, -1.3f}}) {
        BlendPlayerScene scene;
        REQUIRE(scene.AddStill(30, run.lengthFrames) && scene.AddSample(0, run.rateScale) &&
                scene.Start());
        const float length = scene.Clip(0).playLength;
        for (uint32 event = 0; event < EventCount; ++event) {
            REQUIRE(scene.AddEvent(0, static_cast<float>(event) * length /
                                          static_cast<float>(EventCount)));
        }

        const bool isForward = run.playRate * run.rateScale > 0.0f;
        const uint32 step = isForward ? 1 : EventCount - 1;
        // 처음에서 앞으로 가면 0번이 처음이다. 처음이나 끝에서 뒤로 가면 59번이다.
        uint32 expected = isForward ? 0 : EventCount - 1;
        Array<AnimationBlendEventHit> hits(scene.allocator);
        uint32 wrong = 0;
        uint32 count = 0;
        for (uint32 frame = 0; frame < FrameCount; ++frame) {
            scene.Advance(0.0, run.deltaSeconds, run.playRate);
            REQUIRE(Extract(scene, hits));
            // 한 구간 안에서는 재생 방향과 상관없이 번호 순서로 온다. 구간의 이벤트를 세어
            // 비교한다.
            uint32 seen[EventCount] = {};
            for (const AnimationBlendEventHit& hit : hits) {
                ++seen[hit.event.eventIndex];
            }

            for (usize index = 0; index < hits.Size(); ++index) {
                wrong += seen[expected] == 0 ? 1 : 0;
                seen[expected] -= seen[expected] == 0 ? 0 : 1;
                expected = (expected + step) % EventCount;
                ++count;
            }
        }

        CHECK(wrong == 0);
        const double laps = run.deltaSeconds *
                            static_cast<double>(math::Abs(run.playRate * run.rateScale)) *
                            FrameCount / static_cast<double>(length);
        CHECK(math::Abs(static_cast<double>(count) - laps * EventCount) <= 1.5);
    }
}

TEST(BlendPlayer_RootMotion) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddMover(1, 1, 8.0f) && scene.AddMover(1, 2, 32.0f) && scene.AddStill(1, 1) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.AddSample(2) &&
            scene.AddFrame(0, 0.5f) && scene.Start());
    scene.Advance(0.0, 0.0);
    CHECK(!scene.RootMotion());
    // 위치 0.375를 갔다: 0.5 × 3 + 0.5 × 12.
    scene.Advance(0.5, 0.5);
    REQUIRE(scene.RootMotion());
    CHECK(Near(scene.RootMotion()->translation.x, 7.5f, MotionTolerance));

    // 위치 0.75 × 1/2초의 속도다. root motion을 끈 표본의 몫은 움직임 없음이다.
    scene.player.SetPosition(scene.data, 0.0);
    scene.Advance(1.75, 0.5);
    REQUIRE(scene.RootMotion());
    CHECK(Near(scene.RootMotion()->translation.x,
               0.25f * 32.0f * static_cast<float>(scene.player.Position()), MotionTolerance));
    scene.Advance(2.0, 0.5);
    CHECK(!scene.RootMotion());

    // 멈춘 표본의 몫도 움직임 없음이다.
    scene.data.samples[2].clip = 0;
    scene.player.Reset();
    scene.Advance(2.5, 0.5);
    REQUIRE(scene.RootMotion());
    CHECK(Near(scene.RootMotion()->translation.x, 0.5f * 4.0f, MotionTolerance));

    // 끝에 머물면 움직임이 없다.
    scene.Advance(0.0, 9.0, 1.0f, false);
    scene.Advance(0.0, 9.0, 1.0f, false);
    CHECK(!scene.RootMotion());
}

TEST(BlendPlayer_RootMotionLoops) {
    BlendPlayerScene scene;
    REQUIRE(scene.AddMover(1, 1, 8.0f) && scene.AddSample(0) && scene.AddSample(0, -1.0f) &&
            scene.Start());
    scene.Advance(0.0, 0.25);
    scene.Advance(0.0, 3.5);
    REQUIRE(scene.RootMotion());
    CHECK(Near(scene.RootMotion()->translation.x, 28.0f, MotionTolerance));
    scene.Advance(1.0, 2.5);
    REQUIRE(scene.RootMotion());
    CHECK(Near(scene.RootMotion()->translation.x, -20.0f, MotionTolerance));
    // 앞으로 가는 표본과 뒤로 가는 표본이 반씩이면 제자리다.
    scene.Advance(0.5, 1.5);
    REQUIRE(scene.RootMotion());
    CHECK(Near(scene.RootMotion()->translation.x, 0.0f, MotionTolerance));
}

// 자리를 잡은 뒤에는 할당하지 않고, 자리를 잡다가 실패하면 앞의 재생이 그대로다.
TEST(BlendPlayer_Allocation) {
    BlendPlayerScene scene;
    AnimationBlendAxis axis;
    axis.max = 5.0f;
    axis.smoothing = AnimationBlendSmoothing::Average;
    axis.smoothingTime = 0.5f;
    REQUIRE(scene.data.axes.TryPushBack(axis) && scene.AddStill(1, 1) &&
            scene.AddMover(1, 2, 4.0f));
    scene.data.weightSpeed = 1.0f;
    for (uint32 sample = 0; sample < 6; ++sample) {
        REQUIRE(scene.AddSample(sample % 2, sample == 3 ? -1.0f : 1.0f));
    }

    REQUIRE(scene.Start());
    scene.failing.FailFromAttempt(1);
    usize most = 0;
    for (uint32 frame = 0; frame < 300; ++frame) {
        scene.Advance(static_cast<double>(frame % 50) / 10.0, 1.0 / 60.0);
        most = math::Max(most, scene.player.Samples().Size());
        (void)scene.RootMotion();
    }

    CHECK(scene.failing.Attempts() == 0);
    CHECK(most >= 4);
    scene.failing.DisableFailure();
    REQUIRE(scene.player.Initialize(scene.data));
    const uint64 attempts = scene.failing.Attempts();
    REQUIRE(attempts > 0);
    scene.Advance(0.0, 0.25);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        scene.failing.FailOnAttempt(attempt);
        CHECK(!scene.player.Initialize(scene.data));
        CHECK(scene.player.Position() > 0.0 && scene.player.Samples().Size() == 1);
    }
}

} // namespace blend_player_tests_file
} // namespace rocks::test
