#include "BlendMarkerTestSupport.h"

#include <Core/Math/RandomStream.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AG6 시험이다(Docs/Design/AnimationBlend 6.1절, AnimationGraph 18.7절): 블렌드의 나눈 진행.
namespace rocks::test {
namespace blend_player_split_tests_file {

using namespace blend_player_fixture;

AnimationBlendStep StepOf(double input, double deltaSeconds, float playRate = 1.0f,
                          bool loop = true) noexcept {
    AnimationBlendStep step;
    step.input = Vec2d(input, 0.0);
    step.deltaSeconds = deltaSeconds;
    step.playRate = playRate;
    step.loop = loop;
    return step;
}

void Travel(MarkerScene& scene, double input, double deltaSeconds,
            const ClipTravel& travel) noexcept {
    scene.player.BeginAdvance(scene.data, StepOf(input, deltaSeconds));
    scene.player.EndAdvanceWith(scene.data, travel);
}

void MovePosition(BlendPlayerScene& scene, double input, double deltaSeconds,
                  const AnimationBlendPositionMove& move) noexcept {
    scene.player.BeginAdvance(scene.data, StepOf(input, deltaSeconds));
    scene.player.EndAdvanceWith(scene.data, move);
}

// 1초의 [L, R]과 2초의 [R, L]이다. 입력 0.25면 앞의 것이 이끈다.
bool StartPair(MarkerScene& scene) noexcept {
    return scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
           scene.AddSample(0) && scene.AddSample(1) && scene.Start();
}

TEST(BlendPlayer_SplitFollowsTravel) {
    MarkerScene scene;
    REQUIRE(StartPair(scene));
    scene.player.BeginAdvance(scene.data, StepOf(0.25, 0.25, 2.0f));
    CHECK(scene.player.LeadingSample(scene.data) == 0 &&
          scene.player.LeadingSeconds(scene.data) == 0.0);
    CHECK(Near(scene.player.LeadingRate(scene.data), 2.0, Tolerance) &&
          Near(scene.player.OwnPositionSpeed(scene.data), 2.0, Tolerance));
    // 자기 빠르기와 다른 구간을 준다.
    scene.player.EndAdvanceWith(scene.data, ClipTravel{0.0, 0.75, 0});
    CHECK(TravelIs(scene.Of(0), 0.0, 0.75, 0) && TravelIs(scene.Of(1), 1.0, 0.5, 1));
    CHECK(scene.InPhase(0, 1) && Near(scene.player.Position(), 0.75, Tolerance) &&
          Near(scene.player.PositionSpeed(), 3.0, Tolerance));

    // 바퀴를 넘는다. 두 클립의 마커 수가 같아 바퀴 수도 같다.
    Travel(scene, 0.25, 0.25, {0.75, 0.75, 2});
    CHECK(TravelIs(scene.Of(0), 0.75, 0.75, 2) && scene.Of(1).travel.loops == 2);
    CHECK(scene.InPhase(0, 1) && scene.player.PositionLoops() == 2 &&
          Near(scene.player.PositionSpeed(), 8.0, Tolerance));

    // 입력이 바뀌면 이끄는 표본도 바뀌고, 같은 지점에서 이어진다.
    scene.player.BeginAdvance(scene.data, StepOf(0.75, 0.25));
    CHECK(scene.player.LeadingSample(scene.data) == 1);
    const double seconds = scene.player.LeadingSeconds(scene.data);
    CHECK(Near(seconds, 0.5, Tolerance) &&
          Near(scene.player.OwnPositionSpeed(scene.data), 0.5, Tolerance));
    scene.player.EndAdvanceWith(scene.data, ClipTravel{seconds, 1.0, 0});
    CHECK(TravelIs(scene.Of(1), 0.5, 1.0, 0) && TravelIs(scene.Of(0), 0.75, 1.0, 0));
    CHECK(Near(scene.player.Position(), 0.5, Tolerance));
}

// 시작이 지금 자리와 다르면 옮기고, 옮긴 만큼은 구간에도 속도에도 들어가지 않는다.
TEST(BlendPlayer_SplitJumps) {
    MarkerScene scene;
    REQUIRE(StartPair(scene));
    scene.Advance(0.25, 0.25);
    Travel(scene, 0.25, 0.25, {0.75, 1.0, 0});
    CHECK(TravelIs(scene.Of(0), 0.75, 1.0, 0) && TravelIs(scene.Of(1), 0.5, 1.0, 0));
    CHECK(Near(scene.player.PositionSpeed(), 1.0, Tolerance));

    // 옮기고 멈춰 있을 수도 있다.
    Travel(scene, 0.25, 0.25, {0.25, 0.25, 0});
    CHECK(TravelIs(scene.Of(0), 0.25, 0.25, 0) && TravelIs(scene.Of(1), 1.5, 1.5, 0));
    CHECK(!scene.Of(0).travel.Moved() && !scene.Of(1).travel.Moved());
    CHECK(scene.player.PositionSpeed() == 0.0 && scene.player.HasMovingSample());
}

// 옮긴 뒤 나머지는 자기 시간에서 가까운 같은 지점으로 간다. 재생 위치로 찾으면 앞 바퀴로 돌아간다.
TEST(BlendPlayer_SplitJumpKeepsCycle) {
    MarkerScene scene;
    REQUIRE(scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, FourSteps) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.Start());
    scene.Advance(0.25, 1.25);
    CHECK(TravelIs(scene.Of(0), 0.0, 0.25, 1) && TravelIs(scene.Of(1), 0.0, 1.25, 0));
    Travel(scene, 0.25, 0.25, {0.5, 0.75, 0});
    CHECK(TravelIs(scene.Of(0), 0.5, 0.75, 0) && TravelIs(scene.Of(1), 1.5, 1.75, 0));
}

TEST(BlendPlayer_SplitPositionMove) {
    // 배율이 음수인 표본이 이끌면 클립은 거꾸로 간다.
    MarkerScene marked;
    REQUIRE(marked.AddMarked(1, 1, LeftFirst) && marked.AddMarked(1, 2, RightFirst) &&
            marked.AddSample(0, -1.0f) && marked.AddSample(1) && marked.Start());
    MovePosition(marked, 0.25, 0.25, {0.0, 0.25, 0});
    CHECK(TravelIs(marked.Of(0), 1.0, 0.75, 0) && marked.InPhase(0, 1));
    CHECK(marked.player.Position() == 0.25 && Near(marked.player.PositionSpeed(), 1.0, Tolerance));
    MovePosition(marked, 0.25, 0.25, {0.25, 0.25, 1});
    CHECK(TravelIs(marked.Of(0), 0.75, 0.75, -1) && marked.InPhase(0, 1) &&
          marked.player.PositionLoops() == 1);
    MovePosition(marked, 0.25, 0.25, {0.5, 0.625, 0});
    CHECK(TravelIs(marked.Of(0), 0.5, 0.375, 0) && marked.InPhase(0, 1) &&
          marked.player.Position() == 0.625);

    // 마커가 없으면 모든 표본이 재생 위치를 따른다.
    BlendPlayerScene plain;
    REQUIRE(plain.AddStill(1, 1) && plain.AddStill(1, 2) && plain.AddSample(0) &&
            plain.AddSample(1) && plain.Start());
    plain.player.BeginAdvance(plain.data, StepOf(0.5, 0.25));
    CHECK(plain.player.LeadingSample(plain.data) == NoAnimationBlendSample &&
          Near(plain.player.OwnPositionSpeed(plain.data), 0.75, Tolerance));
    plain.player.EndAdvanceWith(plain.data, AnimationBlendPositionMove{0.0, 0.5, 0});
    CHECK(TravelIs(plain.Of(0), 0.0, 0.5, 0) && TravelIs(plain.Of(1), 0.0, 1.0, 0));
    MovePosition(plain, 0.5, 0.25, {0.75, 0.25, 1});
    CHECK(TravelIs(plain.Of(0), 0.75, 0.25, 1) && TravelIs(plain.Of(1), 1.5, 0.5, 1));
    CHECK(plain.player.Position() == 0.25 && plain.player.PositionLoops() == 1 &&
          Near(plain.player.PositionSpeed(), 2.0, Tolerance));
}

TEST(BlendPlayer_SplitMatchPhases) {
    MarkerScene scene;
    scene.data.matchMarkerPhases = true;
    REQUIRE(StartPair(scene));
    Travel(scene, 0.25, 0.25, {0.0, 0.75, 0});
    CHECK(TravelIs(scene.Of(0), 0.0, 0.75, 0) && scene.InPhase(0, 1) &&
          Near(scene.player.Position(), 0.75, Tolerance));

    scene.player.BeginAdvance(scene.data, StepOf(0.25, 0.25));
    CHECK(Near(scene.player.LeadingSeconds(scene.data), 0.75, Tolerance));
    // 이때 재생 위치의 빠르기는 두 표본의 평균이다: 0.75 × 1 + 0.25 × 0.5.
    CHECK(Near(scene.player.LeadingRate(scene.data), 0.875, Tolerance));
    scene.player.EndAdvanceWith(scene.data, ClipTravel{0.75, 0.25, 1});
    CHECK(TravelIs(scene.Of(0), 0.75, 0.25, 1) && scene.InPhase(0, 1) &&
          scene.player.PositionLoops() == 1);
}

// 시간이 흐르지 않은 진행은 속도를 바꾸지 않는다. 앞의 값이 없으면 자기 속도다.
TEST(BlendPlayer_SplitZeroTime) {
    MarkerScene scene;
    REQUIRE(StartPair(scene));
    Travel(scene, 0.25, 0.0, {0.0, 0.0, 0});
    CHECK(Near(scene.player.PositionSpeed(), 1.0, Tolerance) && scene.player.HasMovingSample());
    Travel(scene, 0.25, 0.25, {0.0, 0.5, 0});
    CHECK(Near(scene.player.PositionSpeed(), 2.0, Tolerance));
    Travel(scene, 0.25, 0.0, {0.5, 0.5, 0});
    CHECK(Near(scene.player.PositionSpeed(), 2.0, Tolerance) && !scene.Of(1).travel.Moved());

    // 반복하지 않는 재생이 끝에 멈춰 있어도 앞의 값이다.
    AnimationBlendStep once = StepOf(0.25, 0.25);
    once.loop = false;
    for (const ClipTravel& travel : {ClipTravel{0.5, 1.0, 0}, ClipTravel{1.0, 1.0, 0}}) {
        scene.player.BeginAdvance(scene.data, once);
        scene.player.EndAdvanceWith(scene.data, travel);
        CHECK(Near(scene.player.PositionSpeed(), 2.0, Tolerance));
    }

    // 되돌리면 앞의 값도, 나눈 진행의 앞부분도 버린다.
    scene.player.BeginAdvance(scene.data, StepOf(0.25, 0.25));
    scene.player.Reset();
    Travel(scene, 0.25, 0.0, {0.0, 0.0, 0});
    CHECK(Near(scene.player.PositionSpeed(), 1.0, Tolerance));
}

bool SameSamples(const BlendPlayerScene& a, const BlendPlayerScene& b, double tolerance) noexcept {
    if (a.player.Samples().Size() != b.player.Samples().Size() ||
        !Near(a.player.Position(), b.player.Position(), tolerance) ||
        a.player.PositionLoops() != b.player.PositionLoops()) {
        return false;
    }

    for (usize at = 0; at < a.player.Samples().Size(); ++at) {
        const AnimationBlendSamplePlayback& left = a.player.Samples()[at];
        const AnimationBlendSamplePlayback& right = b.player.Samples()[at];
        if (left.sample != right.sample || left.weight != right.weight ||
            left.sendsEvents != right.sendsEvents ||
            !Near(left.travel.startSeconds, right.travel.startSeconds, tolerance) ||
            !Near(left.travel.endSeconds, right.travel.endSeconds, tolerance) ||
            left.travel.loops != right.travel.loops) {
            return false;
        }
    }

    return true;
}

bool StartRandom(MarkerScene& scene, bool matchPhases) noexcept {
    scene.data.matchMarkerPhases = matchPhases;
    return scene.AddMarked(1, 1, LeftFirst) && scene.AddMarked(1, 2, RightFirst) &&
           scene.AddMarked(1, 2, FourSteps) && scene.AddSample(0) && scene.AddSample(1, 1.5f) &&
           scene.AddSample(2, -0.75f) && scene.Start();
}

// 나눈 진행은 Advance와 같다. 대표 표본이 스스로 갈 구간을 밖에서 만들어 주어도 같다.
void CheckRandom(bool matchPhases) noexcept {
    constexpr uint64 Seed = 6101;
    constexpr uint32 Steps = 3000;
    MarkerScene whole;
    MarkerScene split;
    MarkerScene given;
    REQUIRE(StartRandom(whole, matchPhases) && StartRandom(split, matchPhases) &&
            StartRandom(given, matchPhases));
    const usize attempts = given.failing.Attempts();
    RandomStream random(Seed);
    bool loop = true;
    double input = 0.5;
    for (uint32 step = 0; step < Steps; ++step) {
        if (random.NextUInt32Below(4) == 0) {
            input = static_cast<double>(random.NextFloatInRange(0.0f, 2.0f));
        }

        if (random.NextUInt32Below(20) == 0) {
            loop = !loop;
        }

        const double delta = random.NextUInt32Below(8) == 0
                                 ? 0.0
                                 : static_cast<double>(random.NextFloatInRange(0.01f, 0.7f));
        const float rate = random.NextFloatInRange(-1.0f, 2.0f);
        const AnimationBlendStep next = StepOf(input, delta, rate, loop);
        whole.player.Advance(whole.data, next);
        split.player.BeginAdvance(split.data, next);
        split.player.EndAdvance(split.data);
        REQUIRE(SameSamples(whole, split, 0.0));
        REQUIRE(whole.player.PositionSpeed() == split.player.PositionSpeed());

        given.player.BeginAdvance(given.data, next);
        const uint32 leader = given.player.LeadingSample(given.data);
        REQUIRE(leader != NoAnimationBlendSample);
        const double length =
            static_cast<double>(given.Clip(given.data.samples[leader].clip).playLength);
        given.player.EndAdvanceWith(
            given.data, MoveClipTime(given.player.LeadingSeconds(given.data),
                                     delta * given.player.LeadingRate(given.data), length, loop));
        REQUIRE(SameSamples(whole, given, Tolerance));
        if (loop && delta > 0.0) {
            REQUIRE(Near(whole.player.PositionSpeed(), given.player.PositionSpeed(), Tolerance));
        }
    }

    CHECK(given.failing.Attempts() == attempts);
}

TEST(BlendPlayer_SplitRandom) {
    CheckRandom(false);
}

TEST(BlendPlayer_SplitRandomMatchPhases) {
    CheckRandom(true);
}

} // namespace blend_player_split_tests_file
} // namespace rocks::test
