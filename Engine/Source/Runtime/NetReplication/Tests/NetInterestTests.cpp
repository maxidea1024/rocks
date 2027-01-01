#include "NetInterestTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>

// 어느 연결에 무엇이 가까운지의 고정한 배치들이다(Docs/Design/GameNetworking 7.12–7.17절). 시험의
// tick은 따로 적지 않으면 100 ms라 패스마다 전체 판정을 한다. 떠남 지연은 두 패스다.
namespace rocks::net::test {
namespace net_interest_tests_file {

constexpr double Away = 1.0e6;

TEST(NetInterest_EdgeIsWiderOnTheWayOut) {
    InterestRig rig;
    rig.View(1, 0.0);
    rig.Spawn(1, 1'001.0);
    rig.Spawn(2, 1'000.0);
    rig.Pass();
    CHECK((!rig.Receives(1, 1) && rig.Receives(1, 2)));
    CHECK((rig.interest.DistanceOf(1, 2) == 255 && rig.interest.IsSettled(1)));
    rig.Move(2, 1'100.0);
    rig.Pass(5);
    CHECK((rig.Receives(1, 2) && !rig.interest.IsLeaving(1, 2)));
    rig.Move(2, 1'100.5);
    rig.Pass();
    CHECK((rig.Receives(1, 2) && rig.interest.IsLeaving(1, 2)));
    rig.Move(2, 500.0);
    rig.Pass();
    CHECK((!rig.interest.IsLeaving(1, 2) && rig.interest.DistanceOf(1, 2) == 128));
    rig.Move(2, 1'100.5);
    rig.Pass(2);
    CHECK((rig.Receives(1, 2) && rig.interest.DistanceOf(1, 2) == 255));
    rig.Pass();
    CHECK(!rig.Receives(1, 2));
    // 나간 것은 안쪽 경계로 돌아와야 한다.
    rig.Move(2, 1'050.0);
    rig.Pass(4);
    CHECK(!rig.Receives(1, 2));
}

TEST(NetInterest_LeavingTakesTheSameTimeAtEveryRate) {
    for (const double hz : {10.0, 20.0, 60.0}) {
        for (uint32 phase = 0; phase < 4; ++phase) {
            InterestRig rig;
            rig.tickMs = 1'000.0 / hz;
            rig.View(1, 0.0);
            rig.Spawn(1, 900.0);
            rig.Pass(4 + phase);

            // 50 ms만 나갔다 돌아온다.
            rig.Move(1, 1'200.0);
            rig.Pass(hz > 50.0 ? 3 : 1);
            rig.Move(1, 900.0);
            for (uint32 pass = 0; pass < 30; ++pass) {
                rig.Pass();
                CHECK(rig.Receives(1, 1));
            }

            CHECK(!rig.interest.IsLeaving(1, 1));
            rig.Move(1, 1'200.0);
            const uint64 since = rig.nowMs;
            while (rig.Receives(1, 1) && rig.nowMs < since + 1'000) {
                rig.Pass();
            }

            // 마지막 Pass가 nowMs를 한 tick 올렸다.
            const uint64 took = rig.nowMs - static_cast<uint64>(rig.tickMs) - since;
            // 떠나기를 시작하는 데와 끝난 것을 보는 데 판정 간격이 한 번씩 든다.
            const uint64 round = hz > 50.0 ? 4 * 16 : static_cast<uint64>(rig.tickMs);
            CHECK((took >= 200 && took <= 200 + 2 * round));
        }
    }
}

TEST(NetInterest_DelayOfZeroLeavesAtOnce) {
    InterestRig rig;
    rig.interest.SetSettings({.leaveDelayMs = 0});
    rig.View(1, 0.0);
    rig.Spawn(1, 0.0);
    rig.Pass();
    rig.Move(1, 1'101.0);
    rig.Pass();
    CHECK(!rig.Receives(1, 1));
}

TEST(NetInterest_UnknownPlaceIsNearEverywhere) {
    InterestRig rig(8);
    rig.interest.Fill(1, true);
    rig.interest.SetRange(1, 10.0, true);
    rig.interest.SetRoot(1, 1);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(!rig.interest.SetPlace(1, Vec3d{nan, 0.0, 0.0}, false));
    rig.interest.Judge({.nowMs = 1, .tickMs = 10.0}, rig);
    CHECK((rig.interest.IsNear(1, 1) && rig.interest.IsEverywhere(1)));
    CHECK((rig.interest.DistanceOf(1, 1) == 0 && rig.interest.ReachOf(1) == 0.0));

    // 자리가 생기면 그 자리로 판정하고, 다시 잃어도 앞의 자리를 둔다.
    const Vec3d views[] = {{0.0, 0.0, 0.0}};
    rig.interest.SetViews(1, views);
    CHECK(rig.interest.SetPlace(1, Vec3d{5.0, 0.0, 0.0}, false));
    CHECK(!rig.interest.SetPlace(1, Vec3d{0.0, nan, 0.0}, false));
    rig.interest.Judge({.nowMs = 2, .tickMs = 10.0}, rig);
    CHECK((!rig.interest.IsEverywhere(1) && rig.interest.IsNear(1, 1)));
    CHECK((rig.interest.DistanceOf(1, 1) == 128 && rig.interest.ReachOf(1) == 10.0));
}

TEST(NetInterest_GroupReachesAsFarAsItsWidestMember) {
    InterestRig rig(8, 2);
    // 200 m짜리 배의 뱃머리에 단 포탑이다.
    rig.Spawn(1, 0.0, 15'000.0);
    rig.Spawn(2, 10'001.0, 15'000.0);
    rig.Attach(2, 1);
    rig.View(1, 25'100.0);
    rig.View(2, 25'101.0);
    rig.Pass();
    CHECK((rig.interest.RootOf(2) == 1 && rig.interest.ReachOf(1) == 25'100.0));
    CHECK((rig.Receives(1, 1) && rig.Receives(1, 2) && !rig.Receives(2, 1)));

    // 딸린 것은 반경에 들지 않는다. 뿌리의 것은 언제나 든다.
    rig.interest.SetRange(2, 15'000.0, false);
    rig.interest.SetRange(1, 14'000.0, false);
    rig.Pass(3);
    CHECK((rig.interest.ReachOf(1) == 14'000.0 && !rig.Receives(1, 1) && !rig.Receives(1, 2)));
}

// 승강기의 발판에 붙은 상자가 움직이면 상자에 붙은 등의 거리도 달라진다. 등에는 이동이 적히지
// 않는다.
TEST(NetInterest_MovedMemberRefreshesEveryOffset) {
    InterestRig rig(8);
    rig.Spawn(1, 0.0);
    rig.Spawn(2, 100.0);
    rig.Spawn(3, 200.0);
    rig.Attach(2, 1);
    rig.Attach(3, 2);
    rig.View(1, 5'200.0);
    rig.Pass();
    CHECK((rig.interest.ReachOf(1) == 1'200.0 && !rig.Receives(1, 3)));
    rig.Move(2, 4'100.0);
    rig.Pass();
    CHECK((rig.interest.ReachOf(1) == 5'200.0 && rig.Receives(1, 1) && rig.Receives(1, 3)));

    uint32 asked = 0;
    rig.interest.NoteMemberMoved(1);
    rig.interest.NoteMemberMoved(3);
    rig.interest.NoteMemberMoved(2);
    rig.interest.VisitStale([&](uint32 member, uint32 root) noexcept {
        CHECK((root == 1 && member != 1));
        ++asked;
    });
    CHECK(asked == 2);
    rig.interest.SetOffset(2, platform::PlatformMath::QuietNaN<double>());
    rig.interest.SetOffset(3, 1.0);
    rig.interest.Judge({.nowMs = rig.nowMs, .tickMs = 100.0}, rig);
    CHECK(rig.interest.ReachOf(1) == 1'100.0);
}

// 7.15절의 표 넷이다. 연결마다 다른 줄에 걸리게 한 뒤 붙이며 멀리 옮긴다.
void RunTable(double tickMs, uint32 phase, bool attachesFirst, bool isBackward) noexcept {
    InterestRig rig(8, 4);
    rig.interest.SetSettings({.leaveDelayMs = 1'000});
    rig.tickMs = tickMs;
    // 떠나기는 전체 판정에서만 시작하므로 모든 연결이 한 번씩 할 만큼 돈다.
    const uint32 round = tickMs > 50.0 ? 1 : static_cast<uint32>(66.0 / tickMs + 0.5);
    for (uint32 number = 1; number <= 4; ++number) {
        rig.View(number, number * 10'000.0);
    }

    rig.Spawn(1, 30'000.0);
    rig.Spawn(2, 30'000.0);
    rig.Pass(round);
    rig.Move(1, 20'000.0, true);
    const uint64 left = rig.nowMs;
    rig.Pass(round);
    rig.Move(1, 10'000.0, true);
    rig.Move(2, 90'000.0, true);
    rig.Pass(round + phase);
    CHECK((rig.interest.IsNear(1, 1) && !rig.interest.IsLeaving(1, 1) && !rig.Receives(1, 2)));
    CHECK((rig.interest.IsLeaving(2, 1) && !rig.Receives(2, 2)));
    CHECK((rig.interest.IsLeaving(3, 1) && rig.interest.IsLeaving(3, 2)));
    CHECK((!rig.Receives(4, 1) && !rig.Receives(4, 2)));

    const uint32 root = attachesFirst ? 2 : 1;
    rig.Attach(3 - root, root);
    rig.Move(root, Away, true);
    if (isBackward) {
        rig.SyncRoots(true);
    }

    rig.Pass();
    for (const uint32 index : {1u, 2u}) {
        CHECK(rig.Receives(1, index));
        CHECK(!rig.Receives(2, index));
        CHECK((rig.Receives(3, index) && rig.interest.IsLeaving(3, index)));
        CHECK(!rig.Receives(4, index));
        // 원하지 않는 채로 남은 것이다. 새로 들어온 구성원도 그렇다.
        CHECK(
            (rig.interest.DistanceOf(1, index) == 255 && rig.interest.DistanceOf(3, index) == 255));
    }

    // 셋째 연결의 것은 먼저 떠나기 시작한 때부터 센다.
    while (rig.Receives(3, 1)) {
        CHECK(rig.nowMs <= left + 1'000 + 2 * 66 + 2 * 100);
        CHECK(rig.Receives(1, 2));
        rig.Pass();
    }

    CHECK(rig.nowMs - static_cast<uint64>(tickMs) >= left + 1'000);
    rig.Pass(20 * round);
    CHECK((!rig.Receives(1, 1) && !rig.Receives(1, 2)));
}

TEST(NetInterest_AttachingAgreesByTheTable) {
    for (uint32 at = 0; at < 4; ++at) {
        RunTable(100.0, 0, (at & 1) != 0, (at & 2) != 0);
        for (uint32 phase = 0; phase < 7; ++phase) {
            RunTable(10.0, phase, (at & 1) != 0, (at & 2) != 0);
        }
    }
}

TEST(NetInterest_NewMemberDoesNotChangeTheDelay) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.Spawn(1, 0.0);
    rig.Pass();
    rig.Move(1, 5'000.0);
    rig.Pass();
    CHECK(rig.interest.IsLeaving(1, 1));
    // 떠나는 중인 캐릭터에 막 만든 모자를 씌운다.
    rig.Spawn(2, 5'000.0);
    rig.Attach(2, 1);
    rig.Pass();
    CHECK((rig.Receives(1, 1) && rig.Receives(1, 2) && rig.interest.IsLeaving(1, 2)));
    rig.Pass();
    CHECK((!rig.Receives(1, 1) && !rig.Receives(1, 2)));

    // 모두에게 가던 깃발을 Spatial로 바꾸며 막 만든 먼 차에 붙인다. 차가 생기지 않는다.
    rig.SpawnAlways(3);
    rig.Pass();
    rig.interest.SetRange(3, 1'000.0, true);
    rig.place[3] = Vec3d{Away, 0.0, 0.0};
    rig.SetSpatial(3, true);
    rig.Spawn(4, Away);
    rig.Attach(3, 4);
    rig.Pass();
    CHECK((!rig.Receives(1, 3) && !rig.Receives(1, 4)));
}

// 가깝지 않은 것의 거리는 가까운 적이 있었는지와 무관하다. 소유해서 멀리서도 받는 것의 점수가
// 이 값을 읽는다.
TEST(NetInterest_WhatIsNotNearIsFar) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.Spawn(1, Away);
    CHECK(rig.interest.DistanceOf(1, 1) == 255);
    rig.Pass();
    CHECK((!rig.interest.IsNear(1, 1) && rig.interest.DistanceOf(1, 1) == 255));
    rig.Move(1, 500.0);
    rig.Pass();
    CHECK(rig.interest.DistanceOf(1, 1) == 128);
    rig.Move(1, Away);
    rig.Pass(4);
    CHECK((!rig.interest.IsNear(1, 1) && rig.interest.DistanceOf(1, 1) == 255));

    // 모두에게 가다가 거리로 돌아온 것도 같다.
    rig.Spawn(2, 0.0);
    rig.Pass();
    CHECK(rig.interest.DistanceOf(1, 2) == 0);
    rig.SetSpatial(2, false);
    CHECK(rig.interest.DistanceOf(1, 2) == 0);
    rig.interest.SetSpatial(2, true);
    CHECK((!rig.interest.IsNear(1, 2) && rig.interest.DistanceOf(1, 2) == 255));
}

TEST(NetInterest_FilterCanGoRoundInOneFrame) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.Spawn(1, 900.0);
    rig.Spawn(2, 0.0);
    rig.Spawn(3, 900.0);
    rig.Pass();
    // 바깥 경계 안이라 남는다. 물려준 것이 없으면 안쪽 경계로 판정해 빠진다.
    rig.Move(1, 1'050.0);
    rig.SetSpatial(1, false);
    rig.SetSpatial(1, true);
    rig.Pass();
    CHECK((rig.Receives(1, 1) && !rig.interest.IsLeaving(1, 1)));

    // 멀어진 것은 지연 뒤에 나간다.
    rig.Move(3, Away);
    rig.SetSpatial(3, false);
    CHECK((!rig.interest.IsNear(1, 3) && rig.interest.DistanceOf(1, 3) == 0));
    rig.SetSpatial(3, true);
    rig.Pass();
    CHECK((rig.Receives(1, 3) && rig.interest.IsLeaving(1, 3)));
    rig.Pass(2);
    CHECK(!rig.Receives(1, 3));

    // 떠나는 중이던 것을 Always로 바꾸면 그 bit가 남지 않는다.
    rig.Move(2, Away);
    rig.Pass();
    CHECK(rig.interest.IsLeaving(1, 2));
    rig.SetSpatial(2, false);
    CHECK((!rig.interest.IsLeaving(1, 2) && rig.interest.RootOf(2) == 0));
}

TEST(NetInterest_RejudgingEndsWithTheFilter) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.SpawnAlways(1);
    rig.SpawnAlways(2);
    CHECK(!rig.interest.IsJudged(1));
    rig.Pass();
    CHECK((rig.interest.IsJudged(1) && rig.interest.IsJudged(2)));
    rig.SetSpatial(1, true);
    CHECK(!rig.interest.IsJudged(1));
    rig.SetSpatial(1, false);
    CHECK(rig.interest.IsJudged(1));
    // 판정을 기다리다 없어진 것을 계속 세지 않는다. 판정의 끝이 수를 확인한다.
    rig.SetSpatial(2, true);
    rig.Kill(2);
    rig.SpawnAlways(3);
    rig.Pass();
    CHECK(rig.interest.IsJudged(3));
}

TEST(NetInterest_InheritNeedsASettledObjectAndAJudgedConnection) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.Pass();
    rig.SpawnAlways(1);
    rig.interest.SetRange(1, 10.0, true);
    rig.place[1] = Vec3d{Away, 0.0, 0.0};
    rig.SetSpatial(1, true);
    CHECK(!rig.interest.IsNear(1, 1));
    rig.Pass();
    CHECK((!rig.Receives(1, 1) && rig.interest.IsSettled(1)));

    rig.SetSpatial(1, false);
    REQUIRE(rig.interest.TryAddConnection(2));
    CHECK(!rig.interest.HasJudged(2));
    rig.connections = 2;
    rig.SetSpatial(1, true);
    CHECK((rig.interest.IsNear(1, 1) && !rig.interest.IsNear(2, 1)));
    rig.Pass();
    CHECK((rig.Receives(1, 1) && !rig.Receives(2, 1) && rig.interest.HasJudged(2)));
}

TEST(NetInterest_OwnedAndPinnedGroupsComeFromAnywhere) {
    InterestRig rig(8, 2);
    rig.View(1, 0.0);
    rig.View(2, 0.0);
    rig.Spawn(1, Away);
    rig.Spawn(2, Away);
    rig.Attach(2, 1);
    rig.Spawn(3, -Away);
    rig.Spawn(4, -Away);
    rig.Attach(4, 3);
    rig.tickMs = 10.0;
    rig.Pass(8);
    // 전체 판정을 기다리지 않는다.
    rig.interest.SetOwner(2, 1);
    const uint32 pins[] = {0, 4};
    rig.interest.SetPins(1, pins);
    rig.Pass();
    CHECK((rig.Receives(1, 1) && rig.Receives(1, 2) && !rig.Receives(2, 1)));
    CHECK((rig.Receives(1, 3) && rig.Receives(1, 4) && !rig.Receives(2, 3)));
    CHECK((rig.interest.DistanceOf(1, 1) == 255 && rig.interest.DistanceOf(1, 4) == 255));

    rig.interest.SetOwner(2, 2);
    rig.interest.SetPins(1, {});
    rig.Pass();
    CHECK((rig.Receives(2, 1) && rig.Receives(1, 1) && rig.Receives(1, 3)));
    rig.Pass(40);
    CHECK((rig.Receives(2, 2) && !rig.Receives(1, 1) && !rig.Receives(1, 3)));
    rig.interest.SetOwner(2, 0);
    rig.Pass(40);
    CHECK(!rig.Receives(2, 1));
}

TEST(NetInterest_DependenciesFollowOpenDoors) {
    InterestRig rig(12);
    rig.View(1, 0.0);
    rig.Spawn(1, 0.0);
    for (uint32 index = 2; index <= 6; ++index) {
        rig.Spawn(index, Away * index);
    }

    rig.Attach(4, 3); // 묶음 하나가 함께 온다
    REQUIRE(rig.interest.TryAddDependency(1, 2));
    REQUIRE(rig.interest.TryAddDependency(1, 2));
    REQUIRE(rig.interest.TryAddDependency(2, 4));
    REQUIRE(rig.interest.TryAddDependency(3, 5));
    rig.closed[1][5] = true;
    REQUIRE(rig.interest.TryAddDependency(5, 6));
    rig.Pass();
    CHECK((rig.Receives(1, 2) && rig.Receives(1, 3) && rig.Receives(1, 4)));
    CHECK((!rig.Receives(1, 5) && !rig.Receives(1, 6)));

    // 대상의 문이 열리면 같은 패스에 오고 그 너머로 이어진다.
    rig.tickMs = 10.0;
    rig.Pass(9);
    rig.closed[1][5] = false;
    rig.interest.NoteOpened(1, 5);
    rig.interest.NoteOpened(1, 1);
    rig.Pass();
    CHECK((rig.Receives(1, 5) && rig.Receives(1, 6)));

    // 원본이 닫히면 가까워도 끌어오지 않는다.
    rig.closed[1][1] = true;
    rig.Pass(40);
    CHECK((rig.interest.IsNear(1, 1) && !rig.Receives(1, 2) && !rig.Receives(1, 6)));

    // Spatial이 아닌 원본이다. 더한 패스에 온다.
    rig.SpawnAlways(7);
    rig.Pass(3);
    REQUIRE(rig.interest.TryAddDependency(7, 4));
    rig.Pass();
    CHECK((rig.Receives(1, 3) && rig.Receives(1, 5)));
    rig.Pass(40);
    CHECK((rig.Receives(1, 3) && !rig.interest.IsLeaving(1, 5)));
    rig.interest.RemoveDependency(7, 4);
    rig.interest.RemoveDependency(7, 4);
    rig.Pass(40);
    CHECK(!rig.Receives(1, 3));
}

// 한 패스에 여럿의 문이 열린다. 묶음이 없는 원본끼리는 같은 묶음이 아니다.
TEST(NetInterest_ManyDoorsCanOpenTogether) {
    InterestRig rig(8);
    rig.tickMs = 1.0;
    rig.View(1, 0.0);
    for (const uint32 source : {1u, 2u, 3u}) {
        rig.SpawnAlways(source);
        rig.closed[1][source] = true;
        rig.Spawn(source + 3, Away);
        REQUIRE(rig.interest.TryAddDependency(source, source + 3));
    }

    rig.Pass(3);
    for (const uint32 source : {1u, 2u, 3u}) {
        rig.closed[1][source] = false;
        rig.interest.NoteOpened(1, source);
        rig.interest.NoteOpened(1, source);
    }

    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && rig.Receives(1, 4)));
    CHECK((rig.Receives(1, 5) && rig.Receives(1, 6)));
}

// 정해진 차례는 SetSpatial 바로 뒤다. 묶은 뒤에 불러도 묶음의 bit가 갈린 채 남지 않는다.
TEST(NetInterest_LateInheritAgreesWithTheGroup) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.Spawn(1, Away);
    rig.Spawn(2, Away);
    rig.Attach(2, 1);
    rig.Pass();
    rig.interest.Inherit(1, 2);
    rig.Pass();
    CHECK((!rig.interest.IsNear(1, 1) && !rig.interest.IsNear(1, 2)));
}

TEST(NetInterest_LoopsOfDependenciesLetGo) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    for (uint32 index = 1; index <= 4; ++index) {
        rig.Spawn(index, index == 1 || index == 4 ? 0.0 : Away);
    }

    REQUIRE(rig.interest.TryAddDependency(1, 2));
    REQUIRE(rig.interest.TryAddDependency(2, 3));
    REQUIRE(rig.interest.TryAddDependency(3, 1));
    REQUIRE(rig.interest.TryAddDependency(4, 4));
    rig.Pass(3);
    CHECK((rig.Receives(1, 1) && rig.Receives(1, 2) && rig.Receives(1, 3) && rig.Receives(1, 4)));
    rig.Move(1, Away);
    rig.Move(4, Away);
    rig.Pass(3);
    for (uint32 index = 1; index <= 4; ++index) {
        CHECK(!rig.Receives(1, index));
    }
}

TEST(NetInterest_LeavingSourcePullsNothing) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.tickMs = 10.0;
    rig.interest.SetSettings({.leaveDelayMs = 2'000});
    rig.Spawn(1, 0.0);
    rig.Pass(8);
    rig.Move(1, Away);
    rig.Pass(8);
    CHECK(rig.interest.IsLeaving(1, 1));
    rig.Spawn(2, Away);
    REQUIRE(rig.interest.TryAddDependency(1, 2));
    for (uint32 pass = 0; pass < 10; ++pass) {
        rig.interest.NoteOpened(1, 2);
        rig.Pass();
        CHECK(!rig.Receives(1, 2));
    }
}

TEST(NetInterest_DependenciesAreBoundedAndForgotten) {
    InterestRig rig(40);
    rig.View(1, 0.0);
    rig.Spawn(1, 0.0);
    for (uint32 index = 2; index < 40; ++index) {
        rig.Spawn(index, Away);
    }

    for (uint32 at = 0; at < NetMaxInterestTargets; ++at) {
        REQUIRE(rig.interest.TryAddDependency(1, 2 + at));
    }

    const auto refused = rig.interest.TryAddDependency(1, 30);
    CHECK((!refused && refused.Error() == ErrorCode::CapacityExceeded));
    REQUIRE(rig.interest.TryAddDependency(1, 9));
    rig.Pass();
    CHECK((rig.Receives(1, 2) && rig.Receives(1, 17) && !rig.Receives(1, 30)));

    // 대상을 없애면 자리가 나고, 그 번호를 받은 새 객체는 끌려오지 않는다.
    rig.Kill(9);
    rig.Spawn(9, Away);
    REQUIRE(rig.interest.TryAddDependency(1, 30));
    rig.Pass();
    CHECK((!rig.Receives(1, 9) && rig.Receives(1, 30)));
    rig.Kill(1);
    rig.Spawn(1, 0.0);
    rig.Pass(4);
    CHECK((rig.Receives(1, 1) && !rig.Receives(1, 2) && !rig.Receives(1, 30)));
}

TEST(NetInterest_MissingCellsBlockAllButHeldGroups) {
    InterestRig rig(12);
    rig.View(1, 0.0);
    for (uint32 index = 1; index <= 5; ++index) {
        rig.Spawn(index, 0.0);
        rig.interest.SetRequiresCell(index, index != 4);
        rig.missing[1][index] = true;
    }

    rig.Attach(4, 5); // 뿌리의 것만 본다
    rig.interest.SetOwner(2, 1);
    REQUIRE(rig.interest.TryAddDependency(2, 3));
    rig.Pass();
    CHECK((!rig.Receives(1, 1) && rig.Receives(1, 2) && !rig.Receives(1, 3)));
    CHECK((!rig.Receives(1, 4) && !rig.Receives(1, 5)));

    for (uint32 index = 1; index <= 5; ++index) {
        rig.missing[1][index] = false;
    }

    rig.interest.ForceFull(1);
    rig.tickMs = 10.0;
    rig.Pass();
    CHECK((rig.Receives(1, 1) && rig.Receives(1, 3) && rig.Receives(1, 4)));

    // 기다려 주는 동안에는 남고, 끝나면 지연 없이 나간다.
    rig.waiting[1] = true;
    for (uint32 index = 1; index <= 5; ++index) {
        rig.missing[1][index] = true;
    }

    rig.Attach(1, 5);
    rig.Pass(60);
    CHECK((rig.Receives(1, 1) && rig.Receives(1, 3) && rig.Receives(1, 4)));
    rig.waiting[1] = false;
    rig.interest.ForceFull(1);
    rig.Pass();
    CHECK((!rig.Receives(1, 1) && rig.Receives(1, 2) && !rig.Receives(1, 3)));
    CHECK(!rig.Receives(1, 4));

    // 조건을 끄면 그 패스에 온다.
    rig.interest.SetRequiresCell(5, false);
    rig.Pass();
    CHECK((rig.Receives(1, 5) && rig.Receives(1, 1)));

    // 셀에 막힌 것에 붙이면 받던 것도 지연 없이 나간다.
    rig.Spawn(6, 0.0);
    rig.Pass();
    CHECK(rig.Receives(1, 6));
    rig.Attach(6, 3);
    rig.Pass();
    CHECK((!rig.Receives(1, 6) && !rig.Receives(1, 3)));
}

TEST(NetInterest_UrgentThingsDoNotWait) {
    InterestRig rig(16);
    rig.View(1, 0.0);
    rig.tickMs = 10.0;
    rig.Spawn(1, 5'000.0);
    rig.Spawn(2, 1'020.0);
    rig.Spawn(3, 1'020.0);
    // 마지막 전체 판정 바로 뒤에 맞춘다.
    rig.Pass(2);
    while (rig.interest.Counts().full == 0) {
        rig.Pass();
    }

    rig.Spawn(4, 500.0);
    rig.Move(1, 250.0, true);
    rig.Move(2, 970.0); // 반경의 5%다
    rig.Move(3, 969.0);
    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && rig.interest.Counts().instant == 3));
    CHECK((rig.Receives(1, 1) && !rig.Receives(1, 2) && rig.Receives(1, 3) && rig.Receives(1, 4)));
    CHECK((rig.interest.DistanceOf(1, 1) == 64 && rig.interest.DistanceOf(1, 4) == 128));

    // 조금 움직였어도 순간이동이면 바로다.
    rig.Move(2, 960.0, true);
    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && rig.Receives(1, 2)));

    // 들어오게만 한다. 떠나는 것은 전체 판정이 정한다.
    rig.Move(1, Away, true);
    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && !rig.interest.IsLeaving(1, 1)));
    rig.Pass(6);
    CHECK((rig.Receives(1, 2) && rig.interest.IsLeaving(1, 1)));

    // 떠나는 중이던 것이 돌아오면 바로 지운다.
    while (rig.interest.Counts().full == 0) {
        rig.Pass();
    }

    rig.Move(1, 0.0, true);
    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && !rig.interest.IsLeaving(1, 1)));

    // 구성원이 움직여 반경이 커진 것도 바로다.
    rig.Spawn(6, 3'000.0);
    rig.Spawn(7, 3'000.0);
    rig.Attach(7, 6);
    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && !rig.Receives(1, 6)));
    rig.Move(7, 1'000.0);
    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && rig.Receives(1, 6) && rig.Receives(1, 7)));

    // 반경을 늘린 것도 바로다.
    rig.Spawn(5, 3'000.0);
    rig.Pass();
    rig.interest.SetRange(5, 3'000.0, true);
    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && rig.Receives(1, 5)));
}

TEST(NetInterest_TooManyUrgentThings) {
    for (const uint32 count : {NetInterest::MaxInstant, NetInterest::MaxInstant + 1}) {
        const bool isOver = count > NetInterest::MaxInstant;
        InterestRig rig(count + 1, 3);
        rig.tickMs = 1.0; // 66패스에 한 번
        for (uint32 number = 1; number <= 3; ++number) {
            rig.View(number, 0.0);
        }

        rig.Pass();
        CHECK(rig.interest.Counts().full == 3);
        rig.Pass();
        // 꼭 해야 하는 것이 넘치면 모든 연결이 전체 판정을 한다. 모두 같은 패스에 온다.
        for (uint32 index = 1; index <= count; ++index) {
            rig.Spawn(index, 500.0);
        }

        rig.Pass();
        CHECK(rig.interest.Counts().full == (isOver ? 3 : 0));
        CHECK(rig.interest.Counts().fullForced == (isOver ? 3 : 0));
        for (uint32 index = 1; index <= count; ++index) {
            CHECK((rig.Receives(1, index) && rig.Receives(3, index)));
        }

        // 서두르는 것이 넘치면 넘은 것만 미룬다.
        for (uint32 index = 1; index <= count; ++index) {
            rig.Move(index, Away, true);
        }

        rig.Pass(400);
        for (uint32 index = 1; index <= count; ++index) {
            CHECK(!rig.Receives(2, index));
            rig.Move(index, 500.0, true);
        }

        while (rig.interest.Counts().full != 0) {
            rig.Pass();
        }

        for (uint32 index = 1; index <= count; ++index) {
            rig.Move(index, Away, true);
        }

        rig.Pass(330);
        while (rig.interest.Counts().full == 0) {
            rig.Pass();
        }

        while (rig.interest.Counts().full != 0) {
            rig.Pass();
        }

        for (uint32 index = 1; index <= count; ++index) {
            rig.Move(index, 500.0, true);
        }

        rig.Pass();
        CHECK(rig.interest.Counts().full == 0);
        CHECK(rig.interest.Counts().instantDeferred == (isOver ? 1 : 0));
        uint32 near = 0;
        for (uint32 index = 1; index <= count; ++index) {
            near += rig.Receives(2, index) ? 1 : 0;
        }

        CHECK(near == NetInterest::MaxInstant);
        rig.Pass(67);
        for (uint32 index = 1; index <= count; ++index) {
            CHECK(rig.Receives(2, index));
        }
    }
}

// 묶음 하나에 여럿이 한꺼번에 붙어도 한 번 견준다. 구성원의 수로 세면 전체 판정이 된다.
TEST(NetInterest_ManyNewMembersAreOneGroup) {
    constexpr uint32 Count = 600;
    InterestRig rig(Count + 2, 2);
    rig.tickMs = 1.0;
    rig.View(1, 0.0);
    rig.View(2, Away);
    rig.Spawn(1, 0.0);
    rig.Pass(3);
    for (uint32 index = 2; index <= Count; ++index) {
        rig.Spawn(index, index * 0.1);
        rig.Attach(index, 1);
    }

    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && rig.interest.Counts().instant == 1));
    CHECK(rig.interest.Counts().candidates == 2);
    CHECK((rig.Receives(1, Count) && !rig.Receives(2, Count)));

    // 나갈 때도 셀을 한 번 묻는다.
    rig.Move(1, Away / 2.0, true);
    rig.interest.SetRequiresCell(1, true);
    rig.Pass(70);
    CHECK(rig.interest.IsLeaving(1, Count));
    rig.cellQuestions = 0;
    rig.interest.ForceFull(1);
    rig.Pass();
    CHECK(rig.cellQuestions == 1);
}

TEST(NetInterest_OneConnectionWithManyUrgentThings) {
    for (const uint32 count : {32u, 33u}) {
        InterestRig rig(count + 1, 2);
        rig.tickMs = 1.0;
        for (uint32 index = 1; index <= count; ++index) {
            rig.Spawn(index, Away);
        }

        rig.Pass(2);
        for (uint32 index = 1; index <= count; ++index) {
            rig.interest.SetOwner(index, 2);
            rig.interest.SetOwner(index, 2);
        }

        rig.Pass();
        CHECK(rig.interest.Counts().full == count - 32);
        for (uint32 index = 1; index <= count; ++index) {
            CHECK((rig.Receives(2, index) && !rig.Receives(1, index)));
        }

        rig.Pass();
        CHECK(rig.interest.Counts().full == 0);
    }
}

TEST(NetInterest_FullPassesStaySpread) {
    InterestRig rig(4, 12);
    rig.tickMs = 1'000.0 / 60.0;
    rig.Pass();
    CHECK(rig.interest.Counts().full == 12);
    const auto expectSpread = [&]() noexcept {
        for (uint32 pass = 0; pass < 12; ++pass) {
            rig.Pass();
            CHECK(rig.interest.Counts().full == 3);
        }
    };
    expectSpread();
    for (uint32 number = 1; number <= 12; ++number) {
        rig.interest.ForceFull(number);
    }

    rig.Pass();
    CHECK(rig.interest.Counts().full == 12);
    expectSpread();

    // 간격을 0으로 하면 패스마다다.
    rig.interest.SetSettings({.refineMs = 0});
    rig.Pass();
    CHECK(rig.interest.Counts().full == 12);
}

TEST(NetInterest_ViewsThatJumpAreJudgedAtOnce) {
    InterestRig rig(8);
    rig.tickMs = 1.0;
    rig.Spawn(1, 50'000.0);
    rig.Spawn(2, 0.0);
    rig.Pass(2);
    CHECK(!rig.Receives(1, 2));
    // 시점이 처음 생긴다.
    rig.View(1, 0.0);
    rig.Pass();
    CHECK((rig.Receives(1, 2) && rig.interest.Counts().full == 1));
    rig.View(1, NetInterest::ViewJump);
    rig.Pass();
    CHECK(rig.interest.Counts().full == 0);
    rig.View(1, 50'000.0);
    rig.Pass();
    CHECK((rig.interest.Counts().full == 1 && rig.Receives(1, 1)));

    // 여럿이면 하나라도 안이면 된다. 유한하지 않은 것은 버리고 자리를 넘은 것은 보지 않는다.
    rig.hasView[1] = false;
    Vec3d views[NetMaxInterestViews + 2];
    for (Vec3d& view : views) {
        view = Vec3d{Away, 0.0, 0.0};
    }

    views[0].y = platform::PlatformMath::Infinity<double>();
    views[NetMaxInterestViews] = Vec3d{500.0, 0.0, 0.0};
    rig.Spawn(3, Away * 2.0);
    views[NetMaxInterestViews + 1] = Vec3d{Away * 2.0, 0.0, 0.0};
    rig.interest.SetViews(1, views);
    rig.Pass();
    CHECK((rig.Receives(1, 2) && !rig.interest.IsLeaving(1, 2) && !rig.Receives(1, 3)));
    CHECK((rig.interest.IsLeaving(1, 1) && rig.interest.DistanceOf(1, 2) == 128));

    // 시점이 없으면 거리도 없다. 가깝던 것은 나간다.
    rig.interest.SetViews(1, {});
    rig.interest.SetOwner(3, 1);
    rig.Pass(400);
    CHECK((!rig.Receives(1, 2) && rig.Receives(1, 3) && rig.interest.DistanceOf(1, 3) == 0));
}

TEST(NetInterest_MembersOutliveTheirRoot) {
    InterestRig rig(12);
    rig.View(1, 0.0);
    rig.Spawn(1, 0.0);
    rig.Spawn(2, 200.0);
    rig.Spawn(3, 300.0);
    rig.Attach(2, 1);
    rig.Attach(3, 1);
    rig.Pass();
    // 뿌리가 끝나면 묶음이 없다. 판정하지 않고 bit를 둔다.
    rig.interest.Drop(1);
    rig.isLive[1] = false;
    CHECK((rig.interest.RootOf(2) == 0 && rig.interest.IsNear(1, 2) && rig.interest.IsNear(1, 1)));
    for (uint32 pass = 0; pass < 5; ++pass) {
        rig.interest.Judge({.nowMs = rig.nowMs += 100, .tickMs = 100.0}, rig);
        rig.interest.EndPass();
    }

    CHECK((rig.interest.IsNear(1, 2) && !rig.interest.IsLeaving(1, 2)));
    rig.interest.Drop(1);

    // 번호를 받은 새 객체는 앞의 것과 무관하다.
    rig.parent[2] = 0;
    rig.parent[3] = 0;
    rig.Spawn(1, Away);
    CHECK((!rig.interest.IsNear(1, 1) && !rig.interest.IsSettled(1)));
    rig.Pass();
    CHECK((!rig.Receives(1, 1) && rig.Receives(1, 2) && rig.Receives(1, 3)));

    // 붙은 것끼리 자리를 바꾼다. 뿌리가 서로의 구성원이 된다.
    rig.Attach(2, 3);
    rig.Pass();
    CHECK((rig.interest.RootOf(2) == 3 && rig.interest.RootOf(3) == 3));
    rig.Attach(2, 0);
    rig.Attach(3, 2);
    rig.Attach(2, 1);
    rig.Pass();
    CHECK((rig.interest.RootOf(2) == 1 && rig.interest.RootOf(3) == 1));
    rig.interest.SetRoot(1, 0);
    CHECK((rig.interest.RootOf(2) == 0 && rig.interest.RootOf(1) == 0));
}

TEST(NetInterest_LostMembersAreReportedOnce) {
    InterestRig rig(8);
    for (uint32 index = 1; index <= 5; ++index) {
        rig.Spawn(index, 0.0);
        rig.Attach(index, index == 1 ? 0 : 1);
    }

    rig.Pass();
    const auto lost = [&]() noexcept {
        uint32 bits = 0;
        rig.interest.VisitUngrouped([&](uint32 index) noexcept { bits |= 1u << index; });
        return bits;
    };
    CHECK(lost() == 0);
    // 뿌리가 끝난다. 그사이 끝난 것과 Spatial이 아니게 된 것은 주지 않는다.
    rig.interest.Drop(1);
    rig.interest.Drop(2);
    rig.interest.SetSpatial(3, false);
    CHECK((lost() == (1u << 4 | 1u << 5) && lost() == 0));

    // 필터를 바꾸거나 묶음을 없앤 뿌리의 것도 준다. 스스로 바뀐 것은 부르는 쪽이 안다.
    rig.interest.SetRoot(4, 4);
    rig.interest.SetRoot(5, 4);
    rig.interest.SetSpatial(4, false);
    CHECK(lost() == 1u << 5);
    rig.interest.SetSpatial(4, true);
    rig.interest.SetRoot(5, 4);
    rig.interest.SetRoot(4, 0);
    CHECK(lost() == 1u << 5);

    // 같은 번호를 다시 써도 목록에 두 번 들지 않는다.
    for (uint32 round = 0; round < 40; ++round) {
        rig.interest.SetRoot(4, 4);
        rig.interest.SetRoot(5, 4);
        rig.interest.Drop(4);
        rig.interest.Drop(5);
        rig.interest.Fill(4, true);
        rig.interest.Fill(5, true);
    }

    CHECK(lost() == 1u << 5);
}

// 타고 있던 것이 내리거나, 자식 때문에 먼저 뿌리가 된다. 그때의 자리를 다시 줘야 한다.
TEST(NetInterest_NewRootsAskForTheirPlace) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    for (uint32 index = 1; index <= 3; ++index) {
        rig.Spawn(index, 0.0);
        rig.Attach(index, index - 1);
    }

    rig.Pass();
    rig.Move(1, Away, true);
    rig.Pass();
    rig.Attach(2, 0);
    rig.interest.SetRoot(3, 2); // 2가 뿌리가 된다
    uint32 asked = 0;
    rig.interest.VisitNewRoots([&](uint32 root) noexcept {
        CHECK((root == 2 && rig.interest.PlaceOf(root).x == 0.0));
        ++asked;
    });
    CHECK(asked == 1);
    rig.interest.VisitNewRoots([](uint32) noexcept { CHECK(false); });
    rig.interest.SetRoot(3, 3);
    rig.interest.SetRoot(3, 2);
    rig.interest.SetRoot(3, 3);
    rig.interest.Drop(3);
    rig.interest.VisitNewRoots([](uint32) noexcept { CHECK(false); });
}

TEST(NetInterest_InheritedDelayStartsAtTheNextPass) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.SpawnAlways(1);
    rig.interest.SetRange(1, 10.0, true);
    rig.place[1] = Vec3d{Away, 0.0, 0.0};
    rig.Pass();
    // 서버가 오래 멈췄다.
    rig.nowMs += 5'000;
    rig.SetSpatial(1, true);
    rig.Pass(2);
    CHECK((rig.Receives(1, 1) && rig.interest.IsLeaving(1, 1)));
    rig.Pass();
    CHECK(!rig.Receives(1, 1));
}

TEST(NetInterest_RegisteredAfterJudgingIsNotSettled) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.Spawn(1, 0.0);
    rig.Spawn(4, 0.0);
    rig.Spawn(5, 0.0);
    rig.isRootLost[5] = true; // 묶음이 없어 판정받지 못한다
    rig.SyncRoots();
    rig.interest.Judge({.nowMs = 1, .tickMs = 100.0}, rig);
    rig.Spawn(2, 0.0);
    rig.Spawn(3, 0.0);
    rig.interest.SetRoot(2, 1); // 3은 묶음이 없다
    rig.interest.SetRoot(5, 1);
    rig.interest.EndPass();
    CHECK((rig.interest.IsSettled(4) && !rig.interest.IsSettled(2) && !rig.interest.IsSettled(3)));
    // 묶음이 바뀌었으니 함께 미룬다.
    CHECK((!rig.interest.IsSettled(1) && !rig.interest.IsSettled(5)));
    rig.isRootLost[5] = false;
    rig.isRootLost[3] = true;
    rig.Pass();
    CHECK((rig.interest.IsSettled(1) && rig.interest.IsSettled(2)));
    CHECK((!rig.interest.IsSettled(3) && !rig.Receives(1, 3)));
    rig.isRootLost[3] = false;
    rig.Pass();
    CHECK((rig.interest.IsSettled(3) && rig.Receives(1, 3)));
}

// 셀을 아직 모르는 뿌리다. 묶음의 새것은 자리 잡지 않고, 알게 되면 그 패스에 판정한다.
TEST(NetInterest_UnknownCellsWaitForTheAnswer) {
    InterestRig rig(12);
    NetInterest& interest = rig.interest;
    rig.View(1, 0.0);
    rig.Spawn(1, 0.0);
    interest.SetRequiresCell(1, true);
    rig.Pass();
    CHECK((rig.Receives(1, 1) && interest.IsSettled(1)));
    rig.tickMs = 1.0;
    rig.missing[1][1] = true;
    interest.SetAwaitsCells(1, true);
    rig.Spawn(2, 0.0);
    rig.Attach(2, 1);
    rig.waiting[1] = true;
    rig.Pass(3);
    CHECK((rig.Receives(1, 1) && interest.IsSettled(1) && !interest.IsSettled(2)));
    interest.SetAwaitsCells(1, true); // 바뀐 것이 없다
    rig.missing[1][1] = false;
    interest.SetAwaitsCells(1, false);
    rig.Pass();
    CHECK((rig.Receives(1, 2) && interest.IsSettled(2)));

    uint32 roots = 0;
    const auto count = [&]() noexcept {
        roots = 0;
        interest.VisitCellRoots([&](uint32) noexcept { ++roots; });
        return roots;
    };
    interest.SetRequiresCell(2, true); // 구성원이라 세지 않는다
    CHECK((count() == 1 && interest.HasCellObjects()));
    interest.SetRequiresCell(1, false);
    CHECK((count() == 0 && interest.HasCellObjects()));
    rig.Kill(2);
    CHECK(!interest.HasCellObjects());
    // 새로 이 번호를 쓰는 것에는 앞의 설정이 없다.
    rig.Spawn(2, 0.0);
    interest.SetRequiresCell(2, true);
    interest.SetAwaitsCells(2, true);
    rig.missing[1][2] = true;
    rig.Pass(2);
    CHECK((!rig.Receives(1, 2) && !interest.IsSettled(2)));
    interest.SetRequiresCell(2, false);
    rig.Pass();
    CHECK((rig.Receives(1, 2) && interest.IsSettled(2)));
}

TEST(NetInterest_SettingsAreClamped) {
    InterestRig rig(8);
    rig.interest.SetSettings(
        {.refineMs = 0xffff'ffff, .leaveDelayMs = 70'000, .cellWaitMs = 0xffff'ffff});
    CHECK(rig.interest.CellWaitMs() == 600'000);
    rig.View(1, 0.0);
    rig.Spawn(1, 0.0);
    rig.tickMs = 500.0; // 두 패스에 한 번이다
    rig.Pass(2);
    rig.Move(1, Away);
    rig.Pass(60);
    CHECK((rig.Receives(1, 1) && rig.interest.IsLeaving(1, 1)));
    rig.Pass(3);
    CHECK(!rig.Receives(1, 1));
}

// 셀에 막힌 묶음에 붙어 나가는 원본은 새 대상을 끌어오지 않는다.
TEST(NetInterest_SourceThatIsAboutToLeavePullsNothing) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.tickMs = 1.0;
    rig.Spawn(1, 0.0);
    rig.Spawn(4, 0.0);
    rig.Pass(3);
    rig.Spawn(2, 0.0);
    rig.interest.SetRequiresCell(2, true);
    rig.missing[1][2] = true;
    rig.Attach(1, 2);
    rig.Spawn(3, Away);
    REQUIRE(rig.interest.TryAddDependency(1, 3));
    rig.Pass();
    CHECK((!rig.Receives(1, 1) && !rig.Receives(1, 3)));
    // 함께 바뀌었지만 남는 원본은 끌어온다.
    rig.Spawn(5, 0.0);
    rig.Attach(5, 4);
    rig.Spawn(6, Away);
    REQUIRE(rig.interest.TryAddDependency(4, 6));
    rig.Pass();
    CHECK((rig.interest.Counts().full == 0 && rig.Receives(1, 6)));
}

TEST(NetInterest_ReusedNumbersStartClean) {
    InterestRig rig(8, 2);
    rig.View(1, 0.0);
    rig.View(2, 0.0);
    rig.Spawn(1, 0.0);
    rig.Spawn(2, Away);
    rig.interest.SetOwner(2, 1);
    const uint32 pins[] = {2};
    rig.interest.SetPins(2, pins);
    rig.Pass();
    CHECK((rig.Receives(1, 2) && rig.Receives(2, 2)));
    rig.Kill(2);
    rig.Spawn(2, Away);
    rig.Pass();
    CHECK((!rig.Receives(1, 2) && !rig.Receives(2, 2)));

    rig.interest.SetOwner(2, 1);
    rig.interest.RemoveConnection(1);
    rig.interest.RemoveConnection(1);
    REQUIRE(rig.interest.TryAddConnection(1));
    CHECK((!rig.interest.HasJudged(1) && !rig.interest.IsNear(1, 1)));
    rig.hasView[1] = false;
    for (bool& received : rig.applied[1]) {
        received = false;
    }

    rig.Pass();
    CHECK((!rig.interest.IsNear(1, 1) && !rig.interest.IsNear(1, 2)));
    rig.interest.SetOwner(2, 1);
    rig.Pass();
    CHECK(rig.interest.IsNear(1, 2));
    rig.interest.SetOwner(2, 9); // 없는 연결은 소유자가 아니다
    rig.Pass(3);
    CHECK(!rig.interest.IsNear(1, 2));
}

// 등록과 접속의 할당을 하나씩 실패시킨다. 실패하면 앞의 것이 그대로이고 다시 하면 된다.
TEST(NetInterest_FailedAllocationsChangeNothing) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    const auto failEach = [&](uint32 least, auto&& run) noexcept {
        for (uint64 attempt = 1;; ++attempt) {
            InterestRig rig(4, 1);
            rig.View(1, 0.0);
            rig.Spawn(1, 0.0);
            rig.Spawn(2, Away);
            rig.Pass();
            failing.FailOnAttempt(attempt);
            const auto first = run(rig);
            failing.DisableFailure();
            rig.Pass();
            CHECK(rig.Receives(1, 1));
            if (first) {
                CHECK(attempt > least);
                return;
            }

            CHECK((first.Error() == ErrorCode::OutOfMemory && !rig.Receives(1, 2)));
            REQUIRE(run(rig));
            rig.Pass();
            CHECK(rig.Receives(1, 1));
        }
    };
    failEach(14, [](InterestRig& rig) noexcept { return rig.interest.TryCover(500); });
    failEach(7, [](InterestRig& rig) noexcept { return rig.interest.TryAddConnection(5); });
    failEach(1, [](InterestRig& rig) noexcept { return rig.interest.TryAddDependency(1, 2); });
}

// 자리를 한 번 잡은 뒤에는, 여유 안에서 들고 나는 동안 할당하지 않는다.
TEST(NetInterest_SmallSwingsDoNotAllocate) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    InterestRig rig(1'000, 3);
    rig.View(1, 0.0);
    for (uint32 index = 1; index < 1'000; ++index) {
        rig.Spawn(index, index * 5.0);
        rig.Attach(index, index % 7 == 0 ? index - 1 : 0);
        rig.interest.SetOwner(index, index % 3 == 0 ? 3 : 0);
    }

    // 첫째는 접속할 때 잡아 둔 묶음에 꼭 들고, 나머지는 넘어서 더 잡았다.
    rig.View(2, 2'500.0);
    rig.Pass(5);
    CHECK((rig.Receives(1, 180) && rig.Receives(2, 500) && rig.Receives(3, 999)));
    const usize before = rig.interest.ConnectionBytes(2);
    failing.FailFromAttempt(1);
    for (uint32 swing = 1; swing <= 40; ++swing) {
        rig.View(1, swing % 2 * 150.0);
        rig.View(2, 2'500.0 - swing % 2 * 250.0);
        rig.Pass(4);
        CHECK(rig.Receives(1, 229) == (swing % 2 != 0));
    }

    CHECK((failing.Attempts() == 0 && rig.interest.ConnectionBytes(2) == before));
}

// 자리를 잡지 못한 연결 하나만 표시되고 나머지는 그대로다. 다시 접속하면 처음부터 받는다.
TEST(NetInterest_FailedPagesEndOnlyThatConnection) {
    constexpr uint32 Objects = 1'000;
    constexpr uint32 Connections = 3;
    for (const bool isInherited : {false, true}) {
        uint32 failures = 0;
        bool wasReached = true;
        for (uint64 attempt = 1; wasReached; ++attempt) {
            SystemAllocator system;
            rocks::test::NFailAllocator failing(system);
            ScopedNetAllocatorOverride scope(failing);
            InterestRig rig(Objects, Connections);
            for (uint32 number = 1; number <= Connections; ++number) {
                rig.View(number, 0.0);
            }

            for (uint32 index = 1; index < Objects; ++index) {
                rig.Spawn(index, index * 1.0, 2'000.0);
                rig.Attach(index, index % 7 == 0 ? index - 1 : 0);
            }

            if (isInherited) {
                for (uint32 index = 1; index < Objects; ++index) {
                    rig.SetSpatial(index, false);
                }

                rig.Pass(2);
            }

            failing.FailOnAttempt(attempt);
            for (uint32 index = 1; isInherited && index < Objects; ++index) {
                rig.SetSpatial(index, true);
            }

            rig.Pass();
            wasReached = failing.Attempts() >= attempt;
            failing.DisableFailure();
            rig.Pass(2);
            uint32 failed = 0;
            for (uint32 number = 1; number <= Connections; ++number) {
                if (rig.interest.HasFailed(number)) {
                    ++failed;
                    rig.Reconnect(number);
                    CHECK(!rig.interest.HasFailed(number));
                    rig.Pass();
                }

                uint32 received = 0;
                for (uint32 index = 1; index < Objects; ++index) {
                    received += rig.Receives(number, index) ? 1 : 0;
                }

                CHECK(received == Objects - 1);
            }

            // 묶음 하나를 잡으면 여럿 가운데 뒤의 것은 실패해도 된다.
            CHECK(failed <= (wasReached ? 1U : 0U));
            failures += failed;
        }

        CHECK(failures >= Connections);
    }
}

// 원하는 것을 적을 자리를 늘리지 못한 연결만 끝난다. 함께 판정한 연결과 뒤에 온 연결은 바르다.
TEST(NetInterest_FailedListsEndOnlyThatConnection) {
    class Open final : public NetInterestGates {
    public:
        bool IsOpen(uint32, uint32) const noexcept override {
            return true;
        }

        bool HasCells(uint32, uint32, bool) const noexcept override {
            return true;
        }
    };

    constexpr uint32 Many = 9'000; // 미리 잡아 두는 것보다 많다
    constexpr uint32 Few = 10;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    const Open gates;
    NetInterest interest;
    REQUIRE(interest.TryCover(Many + Few + 1));
    const auto spawn = [&](uint32 index, double x) noexcept {
        interest.Fill(index, true);
        interest.SetRange(index, 1'000.0, true);
        interest.SetRoot(index, index);
        CHECK(interest.SetPlace(index, {x, 0.0, 0.0}, false));
    };
    const auto countNear = [&](uint32 connection) noexcept {
        uint32 count = 0;
        for (uint32 index = 1; index <= Many + Few; ++index) {
            count += interest.IsNear(connection, index) ? 1 : 0;
        }

        return count;
    };
    const Vec3d here[] = {{0.0, 0.0, 0.0}};
    const Vec3d there[] = {{1.0e7, 0.0, 0.0}};
    uint64 nowMs = 0;
    const auto judge = [&]() noexcept {
        interest.StartJudge({.nowMs = nowMs += 100, .tickMs = 100.0});
        for (uint32 number = 1; number <= 3; ++number) {
            interest.JudgeOne(number, 0, gates); // 같은 자리를 이어 쓴다
        }

        interest.FinishJudge();
        interest.EndPass();
    };
    REQUIRE(interest.TryAddConnection(2));
    interest.SetViews(2, there);
    for (uint32 index = 1; index <= Few; ++index) {
        spawn(Many + index, there[0].x + index);
    }

    judge();
    CHECK(countNear(2) == Few);

    REQUIRE(interest.TryAddConnection(1));
    interest.SetViews(1, here);
    for (uint32 index = 1; index <= Many; ++index) {
        spawn(index, index * 0.01);
    }

    failing.FailFromAttempt(1);
    judge();
    CHECK(failing.Attempts() == 1); // 한 번 실패하면 더 청하지 않는다
    failing.DisableFailure();
    CHECK((interest.HasFailed(1) && !interest.IsTableFull(1) && !interest.HasFailed(2)));
    CHECK(countNear(2) == Few);

    REQUIRE(interest.TryAddConnection(3));
    interest.SetViews(3, here);
    interest.RemoveConnection(1);
    judge();
    CHECK((!interest.HasFailed(3) && countNear(3) == Many && countNear(2) == Few));
}

// worker마다의 자리를 잡은 뒤에 는 객체도 모든 자리가 판정한다.
TEST(NetInterest_EveryJudgeCoversNewObjects) {
    class Open final : public NetInterestGates {
    public:
        bool IsOpen(uint32, uint32) const noexcept override {
            return true;
        }

        bool HasCells(uint32, uint32, bool) const noexcept override {
            return true;
        }
    };

    constexpr uint32 Judges = 4;
    const Open gates;
    const Vec3d here[] = {{0.0, 0.0, 0.0}};
    NetInterest interest;
    REQUIRE((interest.TryCover(10) && interest.TryReserveJudges(Judges)));
    for (uint32 number = 1; number <= Judges; ++number) {
        REQUIRE(interest.TryAddConnection(number));
        interest.SetViews(number, here);
    }

    uint64 nowMs = 0;
    for (const uint32 count : {10u, 1'000u, 5'000u}) {
        REQUIRE(interest.TryCover(count));
        const uint32 last = count - 1;
        interest.Fill(last, true);
        interest.SetRange(last, 1'000.0, true);
        interest.SetRoot(last, last);
        CHECK(interest.SetPlace(last, here[0], false));
        interest.StartJudge({.nowMs = nowMs += 100, .tickMs = 100.0});
        for (uint32 number = 1; number <= Judges; ++number) {
            interest.JudgeOne(number, number - 1, gates);
        }

        interest.FinishJudge();
        interest.EndPass();
        for (uint32 number = 1; number <= Judges; ++number) {
            CHECK((interest.IsNear(number, last) && !interest.HasFailed(number)));
        }
    }
}

// 가질 수 있는 자리를 다 쓴 연결이다. 메모리가 없는 것과 같이 멈추고 까닭만 다르다.
TEST(NetInterest_FullTablesFailTheConnection) {
    constexpr uint32 Objects = 32 * NetInterestPageSlots + 10;
    InterestRig rig(Objects, 2);
    rig.interest.LimitPages(1);
    rig.View(1, 0.0);
    rig.View(2, Away);
    for (uint32 index = 1; index < Objects; ++index) {
        rig.Spawn(index, 0.0);
    }

    rig.Pass(2);
    CHECK((rig.interest.HasFailed(1) && rig.interest.IsTableFull(1)));
    CHECK((!rig.interest.HasFailed(2) && !rig.interest.IsTableFull(2)));
    rig.interest.LimitPages(2);
    rig.Reconnect(1);
    rig.Pass(2);
    CHECK((!rig.interest.HasFailed(1) && !rig.interest.IsTableFull(1)));
    CHECK((rig.Receives(1, 1) && rig.Receives(1, Objects - 1)));
    // 뒤에 들어온 연결의 한계도 같다.
    rig.interest.LimitPages(1);
    rig.Reconnect(1);
    rig.Pass(2);
    CHECK(rig.interest.IsTableFull(1));
}

// 받던 묶음에 새로 붙은 것의 자리를 잡지 못한다. 묶음이 이미 멀어 들이지 않고 맞추기만 하는
// 때다. 그 패스의 나머지가 반쯤 맞춘 묶음을 건드리지 않는다.
TEST(NetInterest_JoiningAKeptGroupWithoutMemoryFailsTheConnection) {
    constexpr uint32 Joining = 32 * NetInterestPageSlots; // 접속할 때 잡아 둔 묶음에 들지 않는다
    uint32 failures = 0;
    bool wasReached = true;
    for (uint64 attempt = 1; wasReached; ++attempt) {
        SystemAllocator system;
        rocks::test::NFailAllocator failing(system);
        ScopedNetAllocatorOverride scope(failing);
        InterestRig rig(Joining + 1, 1);
        rig.View(1, 0.0);
        for (uint32 index = 1; index < Joining; ++index) {
            rig.Spawn(index, 0.0);
        }

        rig.Spawn(Joining, Away);
        rig.Pass(2);
        CHECK((rig.Receives(1, 1) && !rig.Receives(1, Joining)));
        rig.Move(1, Away);
        rig.Attach(Joining, 1);
        failing.FailOnAttempt(attempt);
        rig.Pass();
        wasReached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (rig.interest.HasFailed(1)) {
            ++failures;
            CHECK(!rig.interest.IsNear(1, Joining));
            rig.Reconnect(1);
        } else if (!wasReached) {
            CHECK((rig.Receives(1, Joining) && rig.interest.IsLeaving(1, 1)));
        }

        rig.Pass(4);
        CHECK((!rig.interest.HasFailed(1) && rig.Receives(1, 2)));
        CHECK((!rig.Receives(1, 1) && !rig.Receives(1, Joining)));
    }

    CHECK(failures == 1);
}

// Spatial이 아닌 것의 떠나는 중도 자리가 있어야 한다.
TEST(NetInterest_LeavingWithoutMemoryFailsTheConnection) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    InterestRig rig(600, 2);
    for (uint32 index = 1; index < 600; ++index) {
        rig.SpawnAlways(index);
    }

    rig.Pass(2);
    const auto fill = [&](uint32 connection, bool isCopied) noexcept {
        for (uint32 index = 1; index < 600 && !rig.interest.HasFailed(connection); ++index) {
            if (isCopied && index != 1) {
                rig.interest.CopyLeaving(connection, 1, index);
            } else {
                rig.interest.SetLeaving(connection, index, true, 40);
            }

            // 잡지 못한 것은 켜지 않는다.
            CHECK(rig.interest.IsLeaving(connection, index) == !rig.interest.HasFailed(connection));
            CHECK((!rig.interest.IsLeaving(connection, index) ||
                   (rig.interest.HasLeft(connection, index, 240) &&
                    !rig.interest.HasLeft(connection, index, 239))));
        }
    };
    failing.FailFromAttempt(1);
    fill(1, false);
    fill(2, true);
    failing.DisableFailure();
    CHECK((rig.interest.HasFailed(1) && rig.interest.HasFailed(2)));
    rig.Pass();
    CHECK(rig.interest.Counts().full == 0); // 실패한 연결은 판정하지 않는다
    for (const uint32 connection : {1u, 2u}) {
        rig.Reconnect(connection);
        fill(connection, connection == 2);
        CHECK(!rig.interest.HasFailed(connection));
        const usize full = rig.interest.ConnectionBytes(connection);
        for (uint32 index = 1; index < 600; ++index) {
            rig.interest.SetLeaving(connection, index, false);
        }

        rig.interest.ReleasePages();
        CHECK(rig.interest.ConnectionBytes(connection) < full);
        CHECK(!rig.interest.IsLeaving(connection, 5));
    }
}

TEST(NetInterest_CellSizeCanChange) {
    InterestRig rig(8);
    rig.View(1, 0.0);
    rig.Spawn(1, 90'000.0, 100'000.0);
    rig.Pass();
    CHECK(rig.interest.Counts().cellMoves == 0); // 처음 놓은 것은 옮긴 것이 아니다
    rig.Move(1, 91'000.0);
    rig.Pass();
    CHECK(rig.interest.Counts().cellMoves == 0);
    rig.Move(1, 9'000'000.0);
    rig.Pass();
    CHECK(rig.interest.Counts().cellMoves == 1);
    rig.Move(1, 91'000.0);
    rig.Pass(9);
    for (const double size : {1'000.0, 1'000'000.0, 20'000.0}) {
        rig.interest.SetSettings({.cellSize = size});
        rig.Pass();
        CHECK((rig.Receives(1, 1) && !rig.interest.IsLeaving(1, 1)));
        CHECK(rig.interest.ReachOf(1) == 100'000.0);
    }
}

} // namespace net_interest_tests_file
} // namespace rocks::net::test
