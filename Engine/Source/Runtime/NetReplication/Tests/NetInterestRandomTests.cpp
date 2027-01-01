#include "NetInterestTestSupport.h"

#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/Tests/NetJobWorkers.h>

// 만들고, 없애고, 옮기고, 붙이고, 소유·문·의존·필터·셀·시점·접속을 아무렇게나 바꾸며 단순한 계산과
// 견준다. 단순한 계산은 격자도 목록도 없이 패스마다 모든 쌍을 7.13–7.17절의 글대로 구한다.
namespace rocks::net::test {
namespace net_interest_random_tests_file {

constexpr uint32 MaxCount = 70; // bitmap의 둘째 word까지 쓴다
constexpr uint32 Connections = 4;
constexpr double Extent = 6'000.0;

struct Seen {
    uint32 entered = 0;
    uint32 left = 0;
    uint32 returned = 0; // 떠나다가 돌아왔다
    uint32 pulled = 0;   // 의존으로만 가깝다
    uint32 blocked = 0;
    uint32 explained = 0;
    uint32 merged = 0;    // 표가 정했다
    uint32 instant = 0;   // 바로 하는 판정이 들였어야 한다
    uint32 ungrouped = 0; // 묶음 없이 판정을 지났다
};

// 연결 하나와 묶음 하나의 예상이다.
struct Expected {
    bool isNear = false;
    bool isLeaving = false;
    bool isTableNear = false; // 원하는지와 무관하게 표만으로
    bool isInstant = false;   // 전체 판정이 아니어도 이번에 들어와야 한다
    bool mayBePulled = false; // 가까운 원본이 이 묶음을 가리킨다
    bool mayLeave = false;
    uint64 since = 0;
    double distance = 0.0;
};

class Simulation {
public:
    Simulation(uint64 seed, double tickMs, uint32 count, Seen& seen, NetJobRunner* judges) noexcept
        : random_(seed), seen_(seen), count_(count), rig_(count, Connections),
          isFullEveryPass_(tickMs > 50.0) {
        rig_.tickMs = tickMs;
        rig_.keepsPages = seed % 4 == 0;
        rig_.judges = judges;
        for (uint32 number = 1; number <= Connections; ++number) {
            rig_.View(number, Place());
        }
    }

    void Run(uint32 passes) noexcept {
        for (uint32 pass = 0; pass < passes; ++pass) {
            for (uint32 left = random_.NextUInt32Below(4 + count_ / 10); left != 0; --left) {
                Change();
            }

            Drift();
            Step();
        }

        // 가만히 두면 단순한 계산의 원하는 것만 남는다.
        for (uint32 pass = 0; pass < (isFullEveryPass_ ? 5u : 60u); ++pass) {
            Step();
        }

        for (uint32 number = 1; number <= Connections; ++number) {
            FindWanted(number);
            for (uint32 index = 1; index < count_; ++index) {
                if (group_[index] != 0) {
                    CHECK(rig_.interest.IsNear(number, index) == wanted_[group_[index]]);
                    CHECK(!rig_.interest.IsLeaving(number, index));
                }
            }
        }
    }

private:
    double Place() noexcept {
        return (random_.NextDouble01() - 0.5) * Extent;
    }

    uint32 Pick() noexcept {
        return 1 + random_.NextUInt32Below(count_ - 1);
    }

    bool IsJudged(uint32 index) const noexcept {
        return rig_.isLive[index] && rig_.isSpatial[index];
    }

    uint32 RootOf(uint32 index) const noexcept {
        uint32 root = index;
        for (uint32 up = rig_.parent[index]; up != 0 && rig_.isSpatial[up]; up = rig_.parent[up]) {
            root = up;
        }

        return root;
    }

    bool IsUnder(uint32 index, uint32 top) const noexcept {
        while (index != 0 && index != top) {
            index = rig_.parent[index];
        }

        return index == top;
    }

    void Spawn(uint32 index) noexcept {
        if (random_.NextUInt32Below(5) != 0) {
            rig_.Spawn(index, Place());
        } else {
            rig_.SpawnAlways(index);
            rig_.place[index] = Vec3d{Place(), 0.0, 0.0};
        }

        settled_[index] = false;
        isRejudged_[index] = false;
        owner_[index] = 0;
        requires_[index] = random_.NextUInt32Below(4) == 0;
        rig_.interest.SetRequiresCell(index, requires_[index]);
        SetRange(index);
        ForgetDependencies(index);
        for (uint32 number = 1; number <= Connections; ++number) {
            near_[number][index] = false;
            leaving_[number][index] = false;
            isMine_[number][index] = false;
            rig_.closed[number][index] = random_.NextUInt32Below(5) == 0;
            pins_[number] = pins_[number] == index ? 0 : pins_[number];
        }
    }

    void ForgetDependencies(uint32 index) noexcept {
        for (uint32 at = 1; at < count_; ++at) {
            depends_[index][at] = false;
            depends_[at][index] = false;
        }
    }

    void SetRange(uint32 index) noexcept {
        const double range =
            random_.NextUInt32Below(12) == 0 ? 0.0 : 30.0 + random_.NextDouble01() * 900.0;
        const bool counts = random_.NextUInt32Below(6) != 0;
        const bool isSame = range == range_[index] && counts == counts_[index];
        isMust_[index] = isMust_[index] || !isSame || !settled_[index];
        range_[index] = range;
        counts_[index] = counts;
        rig_.interest.SetRange(index, range, counts);
    }

    void Change() noexcept {
        const uint32 index = Pick();
        const uint32 other = Pick();
        const uint32 number = 1 + random_.NextUInt32Below(Connections);
        if (!rig_.isLive[index]) {
            Spawn(index);
            return;
        }

        switch (random_.NextUInt32Below(18)) {
        case 0:
            rig_.Kill(index);
            ForgetDependencies(index);
            // 번호를 같은 프레임에 다시 쓰기도 한다.
            if (random_.NextBool()) {
                Spawn(index);
            }

            break;
        case 1:
        case 2:
            if (rig_.isLive[other] && !IsUnder(other, index)) {
                rig_.Attach(index, other);
                rig_.interest.NoteMemberMoved(index);
            }

            break;
        case 3:
            rig_.Attach(index, 0);
            break;
        case 4:
            rig_.Move(index, Place(), random_.NextBool());
            break;
        case 5:
        case 6:
            ChangeFilter(index, !rig_.isSpatial[index]);
            if (random_.NextBool()) {
                ChangeFilter(index, !rig_.isSpatial[index]);
            }

            break;
        case 7: {
            const uint32 next = random_.NextUInt32Below(Connections + 1);
            isMine_[next][index] = isMine_[next][index] || next != owner_[index];
            owner_[index] = next;
            rig_.interest.SetOwner(index, next);
            break;
        }
        case 8: {
            const uint32 next = random_.NextBool() && rig_.isLive[other] ? other : 0;
            isMine_[number][next] = isMine_[number][next] || next != pins_[number];
            pins_[number] = next;
            const uint32 pins[] = {next};
            rig_.interest.SetPins(number, pins);
            break;
        }
        case 9:
        case 10:
            rig_.closed[number][index] = !rig_.closed[number][index];
            rig_.interest.NoteOpened(number, index);
            for (uint32 at = 1; at < count_; ++at) {
                isMine_[number][index] =
                    isMine_[number][index] || depends_[index][at] || depends_[at][index];
            }

            break;
        case 11:
        case 12:
        case 13:
            if (rig_.isLive[other]) {
                if (depends_[index][other]) {
                    rig_.interest.RemoveDependency(index, other);
                    depends_[index][other] = false;
                } else if (rig_.interest.TryAddDependency(index, other)) {
                    depends_[index][other] = true;
                    isMust_[index] = true;
                }
            }

            break;
        case 14:
            for (uint32 at = 1; at < count_; ++at) {
                rig_.missing[number][at] = random_.NextUInt32Below(3) == 0;
            }

            rig_.waiting[number] = random_.NextBool();
            rig_.interest.ForceFull(number);
            break;
        case 15:
            Reconnect(number);
            break;
        case 16:
            if (random_.NextUInt32Below(8) == 0) {
                rig_.interest.SetSettings(
                    {.cellSize = 1'000.0 + random_.NextDouble01() * 40'000.0});
            }

            rig_.isRootLost[index] = true;
            break;
        default:
            SetRange(index);
            break;
        }

        // 묶음은 패스 밖에서도 구한다.
        if (random_.NextUInt32Below(4) == 0) {
            rig_.SyncRoots(random_.NextBool());
        }
    }

    void Reconnect(uint32 number) noexcept {
        if (random_.NextUInt32Below(4) != 0) {
            return;
        }

        rig_.Reconnect(number);
        pins_[number] = 0;
        for (uint32 index = 1; index < count_; ++index) {
            owner_[index] = owner_[index] == number ? 0 : owner_[index];
            near_[number][index] = false;
            leaving_[number][index] = false;
            isMine_[number][index] = false;
        }
    }

    void ChangeFilter(uint32 index, bool isSpatial) noexcept {
        for (uint32 number = 1; number <= Connections; ++number) {
            const bool isNear = isSpatial && settled_[index] && rig_.interest.HasJudged(number);
            near_[number][index] = isNear;
            leaving_[number][index] = isNear;
            isInherited_[index] = isInherited_[index] || isNear;
        }

        rig_.SetSpatial(index, isSpatial);
        isFilterChanged_[index] = true;
        isRejudged_[index] = isSpatial && settled_[index];
        isMust_[index] = true;
    }

    void Drift() noexcept {
        for (uint32 index = 1; index < count_; ++index) {
            if (rig_.isLive[index] && random_.NextUInt32Below(3) == 0) {
                const Vec3d step{(random_.NextDouble01() - 0.5) * 120.0,
                                 (random_.NextDouble01() - 0.5) * 20.0, 0.0};
                rig_.Move(index, rig_.place[index] + step);
            }
        }

        for (uint32 number = 1; number <= Connections; ++number) {
            Vec3d(&views)[4] = rig_.views[number];
            uint32& count = rig_.viewCount[number];
            switch (random_.NextUInt32Below(80)) {
            case 0:
                count = 0;
                break;
            case 1:
            case 2:
            case 3:
                if (count < 4) {
                    views[count++] = Vec3d{Place(), 0.0, 0.0};
                }

                break;
            case 4:
                count = math::Min(count, 1u);
                break;
            default:
                break;
            }

            for (Vec3d& view : views) {
                view.x += (random_.NextDouble01() - 0.5) * 100.0;
            }
        }
    }

    // 이번 패스의 묶음, 반경, 바뀐 묶음을 구한다.
    void FindGroups() noexcept {
        for (uint32 root = 1; root < count_; ++root) {
            isGroupChanged_[root] = false;
        }

        for (uint32 index = 1; index < count_; ++index) {
            const uint32 before = group_[index];
            group_[index] = IsJudged(index) ? rig_.interest.RootOf(index) : 0;
            const uint32 root = group_[index];
            if (IsJudged(index)) {
                CHECK((root == RootOf(index) || (root == 0 && rig_.isRootLost[index])));
                seen_.ungrouped += root == 0 ? 1 : 0;
            }

            if (before != 0 && before != root) {
                isGroupChanged_[before] = true;
            }

            if (root != 0 && (root != before || isFilterChanged_[index] || !settled_[index])) {
                isGroupChanged_[root] = true;
            }
        }

        for (uint32 root = 1; root < count_; ++root) {
            reach_[root] = range_[root];
        }

        for (uint32 index = 1; index < count_; ++index) {
            const uint32 root = group_[index];
            if (root != 0 && root != index && counts_[index]) {
                const double offset = Distance(rig_.place[index], rig_.place[root]);
                reach_[root] =
                    math::Max(reach_[root], range_[index] + math::Ceil(offset / 100.0) * 100.0);
            }
        }
    }

    double NearestView(uint32 number, uint32 root) const noexcept {
        double nearest = 1.0e300;
        for (uint32 at = 0; at < rig_.viewCount[number]; ++at) {
            nearest = math::Min(nearest, Distance(rig_.views[number][at], rig_.place[root]));
        }

        return nearest;
    }

    bool IsBlocked(uint32 number, uint32 root) const noexcept {
        return requires_[root] && rig_.missing[number][root] &&
               !(isAnyNear_[root] && rig_.waiting[number]);
    }

    // 원하는 뿌리를 바뀌지 않을 때까지 되풀이해 구한다.
    void FindWanted(uint32 number) noexcept {
        for (uint32 root = 1; root < count_; ++root) {
            isAnyNear_[root] = false;
        }

        for (uint32 index = 1; index < count_; ++index) {
            isAnyNear_[group_[index]] = isAnyNear_[group_[index]] || near_[number][index];
        }

        bool isDirect[MaxCount] = {};
        for (uint32 root = 1; root < count_; ++root) {
            const double edge = reach_[root] * (isAnyNear_[root] ? 1.1 : 1.0);
            isDirect[root] = group_[root] == root && NearestView(number, root) <= edge &&
                             !IsBlocked(number, root);
        }

        for (uint32 index = 1; index < count_; ++index) {
            if (group_[index] != 0 && (owner_[index] == number || pins_[number] == index)) {
                isDirect[group_[index]] = true;
            }
        }

        for (uint32 root = 1; root < count_; ++root) {
            wanted_[root] = isDirect[root];
            isDirect_[root] = isDirect[root];
        }

        for (bool isChanged = true; isChanged;) {
            isChanged = false;
            for (uint32 source = 1; source < count_; ++source) {
                if (!rig_.isLive[source] || rig_.closed[number][source] ||
                    (rig_.isSpatial[source] && !wanted_[group_[source]])) {
                    continue;
                }

                for (uint32 target = 1; target < count_; ++target) {
                    const uint32 root = group_[target];
                    if (depends_[source][target] && root != 0 && !rig_.closed[number][target] &&
                        !wanted_[root] && !IsBlocked(number, root)) {
                        wanted_[root] = true;
                        isChanged = true;
                        ++seen_.pulled;
                    }
                }
            }
        }
    }

    // 바로 하는 판정도 알 수 있는 원본이 가리키는 묶음이다. 원본이 방금 가까워졌는데 아직 판정하지
    // 않았으면 다음 전체 판정까지 모른다.
    void FindPulled(uint32 number, bool (&isPulled)[MaxCount],
                    bool (&mayBePulled)[MaxCount]) const noexcept {
        for (uint32 source = 1; source < count_; ++source) {
            const uint32 from = group_[source];
            const bool isStaying = near_[number][source] && !leaving_[number][source];
            const bool isKnown =
                rig_.isLive[source] &&
                (!rig_.isSpatial[source] ||
                 (from != 0 && isStaying && (!isGroupChanged_[from] || isDirect_[from])));
            for (uint32 target = 1; target < count_; ++target) {
                const uint32 root = group_[target];
                if (depends_[source][target] && root != 0 && !rig_.closed[number][source] &&
                    !rig_.closed[number][target]) {
                    mayBePulled[root] = true;
                    isPulled[root] = isPulled[root] || isKnown;
                }
            }
        }
    }

    // 글의 차례대로다: 원하는 것, 표, 들이기, 내보내기.
    void Expect(uint32 number) noexcept {
        FindWanted(number);
        bool isPulled[MaxCount] = {};
        bool mayBePulled[MaxCount] = {};
        FindPulled(number, isPulled, mayBePulled);
        struct Members {
            uint32 count = 0;
            bool isAnyStaying = false;
            bool isAllNear = true;
            bool isMust = false;
            uint64 earliest = ~uint64{0};
        };

        Members members[MaxCount];
        for (uint32 index = 1; index < count_; ++index) {
            Members& group = members[group_[index]];
            ++group.count;
            group.isMust = group.isMust || isMust_[index] || isMine_[number][index];
            if (index == group_[index] || settled_[index]) {
                const bool isNear = near_[number][index];
                group.isAllNear = group.isAllNear && isNear;
                group.isAnyStaying = group.isAnyStaying || (isNear && !leaving_[number][index]);
                if (isNear && leaving_[number][index]) {
                    group.earliest = math::Min(group.earliest, since_[number][index]);
                }
            }
        }

        for (uint32 root = 1; root < count_; ++root) {
            if (group_[root] != root) {
                continue;
            }

            const Members& group = members[root];
            const bool isBlocked = IsBlocked(number, root);
            const bool isTable = isGroupChanged_[root] && group.count > 1;
            Expected next;
            next.isNear = isAnyNear_[root];
            next.isLeaving = next.isNear && !group.isAnyStaying;
            next.since = next.isLeaving ? group.earliest : rig_.nowMs;
            next.isTableNear = isTable && group.isAnyStaying && !isBlocked;
            next.mayLeave = isTable && (isBlocked || !group.isAnyStaying);
            if (isTable && !group.isAnyStaying && !group.isAllNear) {
                next.isNear = false;
                next.isLeaving = false;
            }

            const double distance = NearestView(number, root);
            if (rig_.viewCount[number] != 0) {
                next.distance = distance == 0.0            ? 0.0
                                : distance >= reach_[root] ? 255.0
                                                           : distance / reach_[root] * 255.0;
            }

            seen_.merged += isTable && !wanted_[root] ? 1 : 0;
            seen_.returned += wanted_[root] && next.isLeaving ? 1 : 0;
            next.mayBePulled = mayBePulled[root];
            next.isInstant = (group.isMust || isGroupChanged_[root]) && wanted_[root] &&
                             (isDirect_[root] || isPulled[root]);
            if (wanted_[root]) {
                next.isNear = true;
                next.isLeaving = false;
            } else if (next.isNear) {
                next.isLeaving = true;
                next.distance = 255.0;
                seen_.blocked += isBlocked ? 1 : 0;
                if (isBlocked || rig_.nowMs - next.since >= 200) {
                    next.isNear = false;
                    next.isLeaving = false;
                    next.mayLeave = true;
                }
            }

            expected_[number][root] = next;
        }
    }

    void Compare(uint32 number, uint32 index, bool isFull) noexcept {
        const uint32 root = group_[index];
        const Expected& next = expected_[number][root];
        const bool was = near_[number][index];
        const bool isNear = rig_.interest.IsNear(number, index);
        const bool isLeaving = rig_.interest.IsLeaving(number, index);
        const double distance = rig_.interest.DistanceOf(number, index);
        const auto isAt = [distance](double wanted) noexcept {
            return math::Abs(distance - wanted) <= 0.51;
        };
        // 가깝지 않은 것은 전에 어땠든 가장 멀다.
        CHECK((isNear || !rig_.isLive[index] || !rig_.isSpatial[index] || isAt(255.0)));
        if (isFull) {
            CHECK((isNear == next.isNear && isLeaving == next.isLeaving));
            CHECK((!isNear || isAt(next.distance)));
        } else {
            seen_.instant += next.isInstant && !was ? 1 : 0;
            CHECK((!next.isInstant || (isNear && !isLeaving && isAt(next.distance))));
            // 까닭 없이 들어오거나 일찍 나가지 않는다.
            CHECK((!isNear || was || wanted_[root] || next.isTableNear || next.mayBePulled));
            CHECK((isNear || !was || next.mayLeave));
            CHECK((!isLeaving || isAt(255.0)));
        }

        seen_.entered += isNear && !was ? 1 : 0;
        seen_.left += !isNear && was ? 1 : 0;
        near_[number][index] = isNear;
        leaving_[number][index] = isLeaving;
        since_[number][index] = next.since;
    }

    // 판정 직후에 까닭을 물으면 판정과 같은 답이다. 전체 판정을 하지 않은 연결은 아직 들이거나 빼지
    // 않은 것이 있다.
    void CompareWhy(uint32 number, uint32 index, bool isFull) noexcept {
        const NetInterestWhy why = rig_.interest.Explain(number, index, rig_);
        const uint32 root = group_[index];
        CHECK((why.root == root && !why.isPending && why.reach == reach_[root]));
        CHECK(why.isNear == rig_.interest.IsNear(number, index));
        CHECK(why.isLeaving == rig_.interest.IsLeaving(number, index));
        CHECK((group_[why.widest] == root && why.isBlocked == IsBlockedNow(number, root)));
        CHECK((why.owned == 0 || (owner_[why.owned] == number && group_[why.owned] == root)));
        CHECK((why.pinned == 0 || (pins_[number] == why.pinned && group_[why.pinned] == root)));
        CHECK(
            (why.source == 0 || (depends_[why.source][why.target] && group_[why.target] == root)));
        for (uint32 view = 0; view < rig_.viewCount[number]; ++view) {
            CHECK(why.distances[view] == Distance(rig_.views[number][view], rig_.place[root]));
        }

        if (isFull) {
            CHECK(why.isWanted == (why.isNear && !why.isLeaving));
            seen_.explained += why.isWanted ? 1 : 0;
        }
    }

    // 판정한 뒤의 상태로 본 것이다.
    bool IsBlockedNow(uint32 number, uint32 root) const noexcept {
        const bool isKept = rig_.interest.IsNear(number, root);
        return requires_[root] && rig_.missing[number][root] && !(isKept && rig_.waiting[number]);
    }

    void Step() noexcept {
        // Pass가 하는 것과 같다. 두 번째는 바뀐 것이 없다.
        rig_.SyncRoots(random_.NextBool());
        FindGroups();
        bool isFull[Connections + 1] = {};
        for (uint32 number = 1; number <= Connections; ++number) {
            isFull[number] = isFullEveryPass_ || !rig_.interest.HasJudged(number);
            for (uint32 index = 1; index < count_; ++index) {
                if (isInherited_[index] && leaving_[number][index]) {
                    since_[number][index] = rig_.nowMs;
                }
            }

            Expect(number);
        }

        const uint64 now = rig_.nowMs;
        rig_.Pass();
        CHECK(now < rig_.nowMs);
        for (uint32 number = 1; number <= Connections; ++number) {
            FindWanted(number);
            for (uint32 index = 1; index < count_; ++index) {
                if (group_[index] != 0) {
                    CHECK(rig_.interest.RootOf(index) == group_[index]);
                    CHECK(rig_.interest.ReachOf(group_[index]) == reach_[group_[index]]);
                    CompareWhy(number, index, isFull[number]);
                    Compare(number, index, isFull[number]);
                } else if (IsJudged(index)) {
                    CHECK(rig_.interest.IsNear(number, index) == near_[number][index]);
                    CHECK(rig_.interest.IsLeaving(number, index) == leaving_[number][index]);
                }
            }
        }

        for (uint32 index = 1; index < count_; ++index) {
            settled_[index] = rig_.isLive[index] &&
                              (settled_[index] || !rig_.isSpatial[index] || group_[index] != 0);
            CHECK((!rig_.isLive[index] || rig_.interest.IsSettled(index) == settled_[index]));
            isRejudged_[index] = isRejudged_[index] && group_[index] == 0;
            CHECK((!rig_.isLive[index] ||
                   rig_.interest.IsJudged(index) == (settled_[index] && !isRejudged_[index])));
            isFilterChanged_[index] = false;
            isInherited_[index] = false;
            isMust_[index] = false;
            rig_.isRootLost[index] = false; // 다음 패스에 다시 구한다
            for (auto& mine : isMine_) {
                mine[index] = false;
            }
        }
    }

    RandomStream random_;
    Seen& seen_;
    uint32 count_ = 0;
    InterestRig rig_;
    bool isFullEveryPass_ = false;
    uint32 owner_[MaxCount] = {};
    uint32 pins_[Connections + 1] = {};
    double range_[MaxCount] = {};
    double reach_[MaxCount] = {};
    uint32 group_[MaxCount] = {};
    bool counts_[MaxCount] = {};
    bool requires_[MaxCount] = {};
    bool settled_[MaxCount] = {};
    bool isFilterChanged_[MaxCount] = {};
    bool isRejudged_[MaxCount] = {}; // 자리 잡은 뒤 Spatial로 바뀌어 판정을 기다린다
    bool isInherited_[MaxCount] = {};
    bool isGroupChanged_[MaxCount] = {};
    bool isMust_[MaxCount] = {};
    bool isMine_[Connections + 1][MaxCount] = {};
    bool depends_[MaxCount][MaxCount] = {};
    bool near_[Connections + 1][MaxCount] = {};
    bool leaving_[Connections + 1][MaxCount] = {};
    uint64 since_[Connections + 1][MaxCount] = {};
    Expected expected_[Connections + 1][MaxCount];
    bool isAnyNear_[MaxCount] = {};
    bool isDirect_[MaxCount] = {};
    bool wanted_[MaxCount] = {};
};

// seed에 따라 혼자, 섞은 순서로, worker 셋과 나눠 판정한다.
class Judges {
public:
    Judges() noexcept {
        runner_.SetWorkers(&workers_.scheduler);
    }

    NetJobRunner* For(uint64 seed) noexcept {
        if (seed % 3 == 0) {
            return nullptr;
        }

        if (seed % 3 == 1) {
            runner_.SetShuffled(seed, 3);
        } else {
            runner_.SetParallel();
        }

        return &runner_;
    }

private:
    NetJobWorkers workers_{3};
    NetJobRunner runner_;
};

TEST(NetInterest_MatchesThePlainCalculation) {
    Judges judges;
    Seen seen;
    for (uint64 seed = 1; seed <= 60; ++seed) {
        Simulation(seed, 100.0, seed % 5 == 0 ? MaxCount : 17, seen, judges.For(seed)).Run(200);
    }

    // 견준 것이 비어 있지 않았는지 본다.
    CHECK((seen.entered > 5'000 && seen.left > 5'000 && seen.returned > 500));
    CHECK((seen.pulled > 5'000 && seen.blocked > 200 && seen.merged > 500));
    CHECK((seen.ungrouped > 200 && seen.explained > 50'000));
}

// 패스마다 전체 판정을 하지 않는 rate다. 바로 들어와야 할 것과 까닭 없는 것을 패스마다 보고, 멈추면
// 단순한 계산과 같은지 본다.
TEST(NetInterest_InstantJudgingFollowsTheRules) {
    Judges judges;
    Seen seen;
    for (uint64 seed = 1; seed <= 120; ++seed) {
        const double tickMs = seed % 2 == 0 ? 1'000.0 / 60.0 : 7.0;
        Simulation(seed, tickMs, seed % 5 == 0 ? MaxCount : 17, seen, judges.For(seed)).Run(100);
    }

    CHECK((seen.instant > 5'000 && seen.left > 1'000 && seen.ungrouped > 50));
}

} // namespace net_interest_random_tests_file
} // namespace rocks::net::test
