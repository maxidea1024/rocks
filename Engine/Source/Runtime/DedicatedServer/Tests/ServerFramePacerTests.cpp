#include <DedicatedServer/ServerFramePacer.h>
#include <TestSupport/Test.h>

// 전용 서버 frame 박자의 시험이다(Docs/Design/BuildTargets 3.7절 BS7c).
using namespace rocks;
namespace dedicated_server_frame_pacer_tests_file {

namespace {

constexpr uint64 Second = 1'000'000'000;
// 0이 아닌 시작 시각에서도 같아야 한다.
constexpr uint64 Start = 123'456'789'012;

// 계획대로 정확히 기다린 뒤 frame을 시작한 시각이다.
uint64 StartFrame(ServerFramePacer& pacer, uint64 now, ServerFramePlan& plan) noexcept {
    plan = pacer.PlanFrame(now);
    return now + plan.waitNanoseconds;
}

} // namespace

TEST(ServerFramePacer_FirstFrameStartsAtOnce) {
    ServerFramePacer pacer(60, 4);
    const ServerFramePlan plan = pacer.PlanFrame(Start);
    CHECK(plan.waitNanoseconds == 0 && plan.droppedFrames == 0);
}

TEST(ServerFramePacer_KeepsTheRateWithoutDrift) {
    constexpr uint32 Rates[] = {1, 7, 10, 60, 144, 240, 1000};
    constexpr uint64 Seconds = 600;
    for (const uint32 rate : Rates) {
        ServerFramePacer pacer(rate, 4);
        ServerFramePlan plan;
        uint64 now = StartFrame(pacer, Start, plan);
        uint64 dropped = 0;
        for (uint64 frame = 1; frame <= Seconds * rate; ++frame) {
            now = StartFrame(pacer, now, plan);
            dropped += plan.droppedFrames;
            if (frame % rate == 0) {
                // 정수 초마다 정확히 맞는다(간격을 더해 가면 60 Hz에서 나노초씩 밀린다).
                REQUIRE(now == Start + frame / rate * Second);
            }
        }

        CHECK(dropped == 0);
    }
}

TEST(ServerFramePacer_WaitsOnlyForTheRestOfTheInterval) {
    ServerFramePacer pacer(10, 4);
    (void)pacer.PlanFrame(Start);
    CHECK(pacer.PlanFrame(Start + 30'000'000).waitNanoseconds == 70'000'000);
    // 마감 1 ns 전, 정각이다.
    CHECK(pacer.PlanFrame(Start + 199'999'999).waitNanoseconds == 1);
    CHECK(pacer.PlanFrame(Start + 300'000'000).waitNanoseconds == 0);
}

TEST(ServerFramePacer_CatchesUpWithoutWaiting) {
    ServerFramePacer pacer(10, 4);
    (void)pacer.PlanFrame(Start);
    // 첫 frame이 420 ms 걸렸다. 100·200·300·400 ms의 frame 넷이 밀렸고 상한 안이다.
    const uint64 late = Start + 420'000'000;
    for (uint32 frame = 0; frame < 4; ++frame) {
        const ServerFramePlan plan = pacer.PlanFrame(late);
        CHECK(plan.waitNanoseconds == 0 && plan.droppedFrames == 0);
    }

    // 따라잡은 뒤에는 원래 박자로 돌아간다.
    CHECK(pacer.PlanFrame(late).waitNanoseconds == 80'000'000);
}

TEST(ServerFramePacer_DropsFramesBeyondTheLimit) {
    ServerFramePacer pacer(10, 4);
    (void)pacer.PlanFrame(Start);
    // 100부터 1000 ms까지 frame 열이 밀렸다. 여섯을 버리고 넷을 돈다.
    const uint64 late = Start + 1'000'000'000;
    ServerFramePlan plan = pacer.PlanFrame(late);
    CHECK(plan.waitNanoseconds == 0 && plan.droppedFrames == 6);
    for (uint32 frame = 1; frame < 4; ++frame) {
        plan = pacer.PlanFrame(late);
        CHECK(plan.waitNanoseconds == 0 && plan.droppedFrames == 0);
    }

    CHECK(pacer.PlanFrame(late).waitNanoseconds == 100'000'000);
}

TEST(ServerFramePacer_CountsDueFramesAtTheEdge) {
    // 60 Hz의 간격은 나노초로 나누어떨어지지 않는다. 마감 직전과 정각에 밀린 수가 하나 다르다.
    constexpr uint64 TenthFrame = 10 * Second / 60;
    ServerFramePacer before(60, 1);
    (void)before.PlanFrame(Start);
    CHECK(before.PlanFrame(Start + TenthFrame - 1).droppedFrames == 8);
    ServerFramePacer at(60, 1);
    (void)at.PlanFrame(Start);
    CHECK(at.PlanFrame(Start + TenthFrame).droppedFrames == 9);
}

TEST(ServerFramePacer_LimitsTheSettings) {
    CHECK(ServerFramePacer(0, 0).FramesPerSecond() == 1);
    CHECK(ServerFramePacer(5'000, 1).FramesPerSecond() == ServerFramePacer::MaxFramesPerSecond);
    // 상한 0은 1과 같다: 늦어도 지금 frame은 돈다.
    ServerFramePacer pacer(10, 0);
    (void)pacer.PlanFrame(Start);
    CHECK(pacer.PlanFrame(Start + 500'000'000).droppedFrames == 4);
}

} // namespace dedicated_server_frame_pacer_tests_file
