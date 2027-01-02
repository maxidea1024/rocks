#include <TestSupport/Test.h>
#include <VoiceChat/VoiceDelayEstimator.h>
#include <VoiceChat/VoicePacket.h>

// 도착 편차로 정하는 지연의 시험이다(Docs/Design/AudioSystem 3.69.5절).
using namespace rocks;
namespace voice_delay_estimator_tests_file {

using namespace rocks::voicechat;

namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 Start = 5000 * Millisecond;

uint64 ArrivalOf(uint32 frame, uint64 extraMilliseconds = 0) noexcept {
    return Start +
           (static_cast<uint64>(frame) * VoiceFrameMilliseconds + extraMilliseconds) * Millisecond;
}

} // namespace

TEST(VoiceDelayEstimator_KeepsTheFirstGuessUntilThereAreSamples) {
    VoiceDelayEstimator estimator;
    for (uint32 frame = 0; frame < 19; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame));
        CHECK(estimator.TargetMilliseconds() == InitialVoiceDelayMilliseconds);
    }

    estimator.Add(19, ArrivalOf(19));
    CHECK(estimator.TargetMilliseconds() == 20);
}

TEST(VoiceDelayEstimator_FollowsTheSpreadOfArrivals) {
    VoiceDelayEstimator estimator;
    uint32 frame = 0;
    // 0–50 ms로 흔들린다: 올림한 60 ms에 20 ms를 더한다.
    for (; frame < 300; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame, (frame % 6) * 10));
    }

    CHECK(estimator.TargetMilliseconds() == 80);
    // 고르게 되면 앞의 기록이 밀려난 뒤 줄어든다.
    for (; frame < 600; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame));
    }

    CHECK(estimator.TargetMilliseconds() == 20);
}

TEST(VoiceDelayEstimator_IgnoresRareSpikes) {
    VoiceDelayEstimator estimator;
    for (uint32 frame = 0; frame < 200; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame, frame % 50 == 7 ? 200 : 0));
    }

    CHECK(estimator.TargetMilliseconds() == 20);
}

TEST(VoiceDelayEstimator_DoesNotCountSilence) {
    VoiceDelayEstimator estimator;
    uint32 frame = 0;
    for (uint32 talk = 0; talk < 10; ++talk) {
        for (uint32 index = 0; index < 25; ++index, ++frame) {
            estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame));
        }

        // 3초 쉰다. 칸 번호는 그동안에도 오른다.
        frame += 150;
    }

    CHECK(estimator.TargetMilliseconds() == 20);
}

TEST(VoiceDelayEstimator_DoesNotCountClockDriftAcrossALongSilence) {
    VoiceDelayEstimator estimator;
    for (uint32 frame = 0; frame < 100; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame));
    }

    // 10분 쉬는 동안 두 시계가 120 ms 어긋났다.
    for (uint32 frame = 30'100; frame < 30'200; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame, 120));
        CHECK(estimator.TargetMilliseconds() == 20);
    }
}

TEST(VoiceDelayEstimator_KeepsTheTargetWhenTheTalkerStartsOver) {
    VoiceDelayEstimator estimator;
    for (uint32 frame = 0; frame < 200; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame, (frame % 6) * 10));
    }

    REQUIRE(estimator.TargetMilliseconds() == 80);
    // 번호가 0으로 돌아가면 상대 지연이 4초 뛴다.
    for (uint32 frame = 0; frame < 19; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(200 + frame));
        CHECK(estimator.TargetMilliseconds() == 80);
    }

    estimator.Add(19, ArrivalOf(219));
    CHECK(estimator.TargetMilliseconds() == 20);
}

TEST(VoiceDelayEstimator_CrossesTheFrameNumberWrap) {
    VoiceDelayEstimator estimator;
    for (uint32 frame = 65400; frame < 65700; ++frame) {
        estimator.Add(static_cast<uint16>(frame), ArrivalOf(frame));
    }

    CHECK(estimator.TargetMilliseconds() == 20);
}

} // namespace voice_delay_estimator_tests_file
