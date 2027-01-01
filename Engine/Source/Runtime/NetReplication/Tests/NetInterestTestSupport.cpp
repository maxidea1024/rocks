#include "NetInterestTestSupport.h"

#include <NetBase/NetTime.h>
#include <TestSupport/Test.h>
#include <Base/InitializerList.h>

namespace rocks::net::test {

InterestRig::InterestRig(uint32 objectCount, uint32 connectionCount) noexcept
    : objects(objectCount), connections(connectionCount) {
    REQUIRE(interest.TryCover(objects));
    for (uint32 number = 1; number <= connections; ++number) {
        REQUIRE(interest.TryAddConnection(number));
    }
}

void InterestRig::Spawn(uint32 index, double x, double range) noexcept {
    interest.Fill(index, true);
    interest.SetRange(index, range, true);
    isLive[index] = true;
    isSpatial[index] = true;
    isPlaceDue[index] = true;
    isRootDue[index] = true;
    isRootLost[index] = false;
    parent[index] = 0;
    place[index] = Vec3d{x, 0.0, 0.0};
    for (uint32 number = 1; number <= connections; ++number) {
        applied[number][index] = false;
    }
}

void InterestRig::SpawnAlways(uint32 index) noexcept {
    interest.Fill(index, false);
    isLive[index] = true;
    isSpatial[index] = false;
    parent[index] = 0;
}

void InterestRig::Kill(uint32 index) noexcept {
    interest.Drop(index);
    isLive[index] = false;
    for (uint32 at = 1; at < objects; ++at) {
        parent[at] = parent[at] == index ? 0 : parent[at];
    }
}

void InterestRig::Attach(uint32 index, uint32 to) noexcept {
    parent[index] = to;
}

void InterestRig::Move(uint32 index, const Vec3d& to, bool teleport) noexcept {
    // 붙은 것은 함께 간다.
    const Vec3d delta = to - place[index];
    for (uint32 at = 1; at < objects; ++at) {
        uint32 up = at;
        while (up != 0 && up != index) {
            up = parent[up];
        }

        if (up == index && at != index) {
            place[at] += delta;
            // 부모에서 온 이동은 뿌리의 것만 적힌다.
            isPlaceDue[at] = isPlaceDue[at] || interest.RootOf(at) == at;
            if (interest.RootOf(index) == 0) {
                interest.NoteMemberMoved(at); // 가운데 것의 묶음을 몰라 아래에서 알릴 수 없다
            }
        }
    }

    place[index] = to;
    isTeleport[index] = teleport;
    isPlaceDue[index] = true;
    interest.NoteMemberMoved(index);
}

void InterestRig::SetSpatial(uint32 index, bool spatial) noexcept {
    const bool before = isSpatial[index];
    bool received[MaxConnections + 1] = {};
    for (uint32 number = 1; number <= connections; ++number) {
        received[number] = !before || interest.IsNear(number, index);
    }

    isSpatial[index] = spatial;
    isPlaceDue[index] = true;
    isRootDue[index] = true;
    interest.SetSpatial(index, spatial);
    for (uint32 number = 1; number <= connections; ++number) {
        if (spatial && received[number]) {
            interest.Inherit(number, index);
        }

        // 서버는 필터가 바뀐 자리에서 범위를 다시 정한다.
        applied[number][index] = !spatial || interest.IsNear(number, index);
    }
}

void InterestRig::View(uint32 connection, double x) noexcept {
    views[connection][0] = Vec3d{x, 0.0, 0.0};
    viewCount[connection] = 1;
    hasView[connection] = true;
}

void InterestRig::Reconnect(uint32 connection) noexcept {
    interest.RemoveConnection(connection);
    REQUIRE(interest.TryAddConnection(connection));
    for (bool& received : applied[connection]) {
        received = false;
    }
}

void InterestRig::SyncRoots(bool backward) noexcept {
    interest.VisitUngrouped([this](uint32 index) noexcept {
        CHECK((isLive[index] && isSpatial[index]));
        isRootDue[index] = true;
    });
    for (uint32 step = 1; step < objects; ++step) {
        const uint32 index = backward ? objects - step : step;
        if (!isLive[index] || !isSpatial[index]) {
            continue;
        }

        uint32 root = index;
        for (uint32 up = parent[index]; up != 0 && isSpatial[up]; up = parent[up]) {
            root = up;
        }

        const uint32 before = interest.RootOf(index);
        CHECK((before != 0 || isRootDue[index] || isRootLost[index]));
        if (isRootLost[index] && before != index) {
            interest.SetRoot(index, 0);
            isRootDue[index] = true;
            continue;
        }

        interest.SetRoot(index, root);
        isRootDue[index] = false;
        isRootLost[index] = false;
    }
}

void InterestRig::Pass(uint32 count) noexcept {
    for (; count != 0; --count) {
        if (!keepsPages) {
            interest.ReleasePages();
        }

        SyncRoots();
        interest.VisitNewRoots([this](uint32 root) noexcept { isPlaceDue[root] = true; });
        for (uint32 index = 1; index < objects; ++index) {
            if (isLive[index] && isSpatial[index] && isPlaceDue[index]) {
                (void)interest.SetPlace(index, place[index], isTeleport[index]);
                isTeleport[index] = false;
                isPlaceDue[index] = false;
            }
        }

        interest.VisitStale([this](uint32 member, uint32 root) noexcept {
            interest.SetOffset(member, Distance(place[member], place[root]));
        });
        for (uint32 number = 1; number <= connections; ++number) {
            if (hasView[number]) {
                interest.SetViews(number, Span<const Vec3d>(views[number], viewCount[number]));
            }
        }

        const NetInterestPass pass{
            .nowMs = nowMs, .tickMs = tickMs, .watched = NetWatchedTime(NetMsToNs(nowMs))};
        if (judges == nullptr) {
            interest.Judge(pass, *this);
        } else {
            REQUIRE(interest.TryReserveJudges(judges->WorkerCount()));
            interest.StartJudge(pass);
            // 없는 번호도 섞인다.
            judges->Run(usize{connections} + 2, [&](usize at, uint32 worker) noexcept {
                interest.JudgeOne(static_cast<uint32>(at) + 1, worker, *this);
            });
            interest.FinishJudge();
        }

        for (uint32 number = 1; number <= connections; ++number) {
            interest.VisitMarked(number, [&](uint32 index) noexcept {
                applied[number][index] = interest.IsNear(number, index);
            });
            for (uint32 index = 1; index < objects; ++index) {
                if (isLive[index] && isSpatial[index]) {
                    CHECK(applied[number][index] == interest.IsNear(number, index));
                    const uint32 root = interest.RootOf(index);
                    if (root == 0 || interest.HasFailed(number)) {
                        continue;
                    }

                    CHECK(interest.IsNear(number, index) == interest.IsNear(number, root));
                    CHECK(interest.IsLeaving(number, index) == interest.IsLeaving(number, root));
                }
            }
        }

        interest.EndPass();
        for (uint32 number = 1; number <= connections; ++number) {
            CHECK(interest.ArePagesRight(number));
        }

        nowMs += static_cast<uint64>(tickMs);
    }
}

} // namespace rocks::net::test
