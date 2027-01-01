#include <TestSupport/Test.h>
#include <NetBase/NetStageClock.h>

namespace rocks::net::test {

// 단계를 어떻게 옮겨도 합이 전체와 같다.
TEST(NetStageClock_StagesAddUpToTheWhole) {
    NetStageClock clock;
    clock.Begin(NetStage::ReceiveSocket, 100);
    CHECK(clock.Enter(NetStage::ReceiveProcess, 130) == NetStage::ReceiveSocket);
    clock.End(150);
    // 구간 사이의 시간은 세지 않는다.
    clock.Begin(NetStage::SendPrepare, 1'000);
    (void)clock.Enter(NetStage::SendWrite, 1'005);
    // 쓰는 사이에 소켓으로 내보내고 돌아온다.
    const NetStage previous = clock.Enter(NetStage::SendFlush, 1'025);
    CHECK(previous == NetStage::SendWrite);
    (void)clock.Enter(previous, 1'028);
    clock.End(1'040);

    CHECK(clock.Current().ElapsedNs(NetStage::ReceiveSocket) == 30);
    CHECK(clock.Current().ElapsedNs(NetStage::ReceiveProcess) == 20);
    CHECK(clock.Current().ElapsedNs(NetStage::SendPrepare) == 5);
    CHECK(clock.Current().ElapsedNs(NetStage::SendWrite) == 32);
    CHECK(clock.Current().ElapsedNs(NetStage::SendFlush) == 3);
    CHECK(clock.Current().ElapsedNs(NetStage::SendFinish) == 0);
    CHECK(clock.Current().TotalNs() == 90);

    clock.FinishTick();
    CHECK(clock.Current().TotalNs() == 0 && !clock.IsRunning());
    CHECK(clock.Last().TotalNs() == 90 && clock.Last().ElapsedNs(NetStage::SendWrite) == 32);
}

// 나눠 돈 일은 단계마다 더하고, 함께 돈 스레드는 가장 많은 때의 것이다.
TEST(NetStageClock_AddsTheSharedWork) {
    NetStageClock clock;
    clock.NoteWork(NetStage::SendJudge, {.workNs = 9, .workers = 9, .repaired = 9}); // 구간 밖이다
    clock.Begin(NetStage::SendPrepare, 0);
    clock.NoteWork(NetStage::SendCapture, {.workNs = 5, .workers = 2, .repaired = 1});
    clock.NoteWork(NetStage::SendWrite, {.workNs = 7, .workers = 4, .repaired = 2});
    clock.NoteWork(NetStage::SendWrite, {.workNs = 8, .workers = 3});
    clock.End(10);
    clock.FinishTick();
    CHECK((clock.Last().WorkNs(NetStage::SendCapture) == 5 &&
           clock.Last().WorkNs(NetStage::SendWrite) == 15));
    CHECK((clock.Last().WorkNs(NetStage::SendJudge) == 0 && clock.Last().workers == 4));
    CHECK((clock.Last().repaired == 3 && clock.Current().repaired == 0));
}

// 나눠 도는 단계의 CPU 시간은 게임 스레드가 혼자 한 것과 스레드마다 일한 것의 합이다.
TEST(NetStageClock_CpuTimeCountsTheLoneWorkToo) {
    NetStageClock clock;
    clock.Begin(NetStage::SendCapture, 0);
    // 혼자 40, 나눠 60(그동안 넷이 모두 200을 일했다).
    clock.NoteWork(NetStage::SendCapture, {.workNs = 150, .elapsedNs = 45, .workers = 4});
    clock.NoteWork(NetStage::SendCapture, {.workNs = 50, .elapsedNs = 15, .workers = 4});
    (void)clock.Enter(NetStage::SendJudge, 100);
    // 두 시계의 읽는 때가 달라 나눠 돈 구간이 조금 길 수 있다.
    clock.NoteWork(NetStage::SendJudge, {.workNs = 30, .elapsedNs = 12, .workers = 3});
    (void)clock.Enter(NetStage::SendFlush, 110);
    clock.End(117);
    clock.FinishTick();
    CHECK(clock.Last().CpuNs(NetStage::SendCapture) == 240);
    CHECK(clock.Last().CpuNs(NetStage::SendJudge) == 30);
    CHECK(clock.Last().CpuNs(NetStage::SendFlush) == 7);
    CHECK(clock.Last().CpuNs(NetStage::SendWrite) == 0);
}

// 구간 밖에서는 재지 않는다. 끝점만 쓰는 도구와 시험이 그렇다.
TEST(NetStageClock_IgnoresStagesOutsideASpan) {
    NetStageClock clock;
    (void)clock.Enter(NetStage::SendWrite, 100);
    (void)clock.Enter(NetStage::SendFlush, 900);
    clock.End(1'000);
    CHECK(clock.Current().TotalNs() == 0 && !clock.IsRunning());
}

TEST(NetStageClock_KeepsTheSlowestConnection) {
    NetStageClock clock;
    clock.NoteConnection(5);
    clock.NoteConnection(9);
    clock.NoteConnection(7);
    CHECK(clock.Current().longestConnectionNs == 9);
    clock.FinishTick();
    CHECK(clock.Current().longestConnectionNs == 0);
}

// 받는 도중에 보내면 바깥 구간의 한 부분이 되고, 돌아오면 앞의 단계가 이어진다.
TEST(NetStageClock_NestedSpansReturnToTheStageBefore) {
    NetStageClock clock;
    {
        const NetStageSpan outer(clock, NetStage::ReceiveProcess);
        CHECK(outer.IsOuter() && clock.IsRunning());
        {
            const NetStageSpan inner(clock, NetStage::SendPrepare);
            CHECK(!inner.IsOuter());
            CHECK(clock.Enter(NetStage::SendFinish) == NetStage::SendPrepare);
        }

        CHECK(clock.IsRunning());
        CHECK(clock.Enter(NetStage::ReceiveProcess) == NetStage::ReceiveProcess);
    }

    CHECK(!clock.IsRunning());
}

} // namespace rocks::net::test
