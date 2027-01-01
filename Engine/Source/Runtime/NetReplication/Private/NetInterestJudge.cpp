#include <NetReplication/NetInterest.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetJobRunner.h>
#include <Platform/Fatal.h>

namespace rocks::net {

void NetInterest::Judge(const NetInterestPass& pass, const NetInterestGates& gates) noexcept {
    StartJudge(pass);
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        JudgeOne(number, 0, gates);
    }

    FinishJudge();
}

void NetInterest::StartJudge(const NetInterestPass& pass) noexcept {
    ++pass_;
    nowMs_ = pass.nowMs;
    counts_ = NetInterestCounts{};
    RefreshReach();
    counts_.cellMoves = cellMoves_;
    cellMoves_ = 0;

    const double passes = pass.tickMs > 0.0 ? settings_.refineMs / pass.tickMs : 0.0;
    fullPeriod_ = passes < 1.5 ? 1 : static_cast<uint64>(math::Min(passes, 1.0e9) + 0.5);
    isInstantOverflow_ = GatherInstant();
}

void NetInterest::JudgeOne(uint32 number, uint32 worker,
                           const NetInterestGates& gates) const noexcept {
    NetJobRunner::RequireWorker(worker,
                                "NetInterest::JudgeOne was given the number of another worker");
    if (worker >= judging_.Size()) {
        platform::Fatal("NetInterest::JudgeOne needs TryReserveJudges first");
    }

    if (ConnectionOf(number) == nullptr) {
        return;
    }

    Connection& connection = *connections_[number - 1];
    if (connection.hasFailed) {
        return;
    }

    Judging& judging = *judging_[worker];
    StartInherited(connection);
    const bool isDue = IsFullDue(number, connection, fullPeriod_);
    const bool isFull = isDue || isInstantOverflow_ || connection.instantCount > MaxOwnInstant;
    judging.full += isFull ? 1 : 0;
    judging.fullForced += isFull && !isDue ? 1 : 0;
    JudgeConnection(number, connection, isFull, gates, judging);
}

void NetInterest::FinishJudge() noexcept {
    for (UniquePtr<Judging>& judging : judging_) {
        counts_.candidates += judging->candidates;
        counts_.full += judging->full;
        counts_.fullForced += judging->fullForced;
        judging->candidates = 0;
        judging->full = 0;
        judging->fullForced = 0;
    }

    const auto empty = [this](Array<uint32>& list, Flags flag) noexcept {
        for (const uint32 index : list) {
            uint16& flags = objects_[index].flags;
            flags = static_cast<uint16>(flags & ~uint32{flag});
        }

        list.Clear();
    };
    empty(changed_, InChanged);
    empty(must_, InMust);
    empty(hurry_, InHurry);
    empty(inherited_, InInherited);
}

Result<void> NetInterest::TryReserveJudges(uint32 workers) noexcept {
    while (judging_.Size() < workers) {
        auto made = UniquePtr<Judging>::TryMake(NetAllocator());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto covered = TryCoverJudging(*made.Value(), count_); !covered) {
            return covered;
        }

        if (auto added = judging_.TryPushBack(Move(made.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NetInterest::TryCoverJudging(Judging& judging, uint32 count) noexcept {
    if (auto grown = NetTryGrowTo(judging.wanted, (usize{count} + WordBits - 1) / WordBits);
        !grown) {
        return grown;
    }

    return judging.roots.TryReserve(math::Min(count, StartRoots));
}

// 바로 판정할 것을 묶음마다 하나로 모은다. 구성원마다 하면, 큰 묶음에 여럿이 붙은 패스에 그 고리를
// 구성원의 수만큼 되풀이해 돈다. 꼭 해야 하는 것이 넘치면 참이고, 모든 연결이 전체 판정을 한다.
bool NetInterest::GatherInstant() noexcept {
    instant_.Clear();
    if (must_.IsEmpty() && hurry_.IsEmpty()) {
        return false;
    }

    Array<uint64>& seen = judging_[0]->wanted; // 겹친 것을 거르는 데 잠시 빌린다
    const auto add = [&](uint32 index) noexcept {
        const Object& object = objects_[index];
        const uint32 unit = (object.flags & Spatial) != 0 ? object.root : index;
        if ((object.flags & Live) != 0 && unit != 0 && !Has(seen, unit)) {
            Put(seen, unit, true);
            [[maybe_unused]] const auto added = instant_.TryPushBack(unit);
            ROCKS_ASSERT(static_cast<bool>(added));
        }
    };
    for (const uint32 index : must_) {
        add(index);
    }

    const usize required = instant_.Size();
    for (const uint32 index : hurry_) {
        add(index);
    }

    for (const uint32 unit : instant_) {
        Put(seen, unit, false);
    }

    if (required > MaxInstant) {
        instant_.Clear();
        return true;
    }

    const usize kept = math::Min(instant_.Size(), required + MaxInstant);
    counts_.instantDeferred = static_cast<uint32>(instant_.Size() - kept);
    counts_.instant = static_cast<uint32>(kept);
    [[maybe_unused]] const auto cut = instant_.TryResize(kept);
    ROCKS_ASSERT(static_cast<bool>(cut));
    return false;
}

// 앞의 Judge가 오래전일 수 있다. 물려받은 것의 지연은 지금부터 센다.
void NetInterest::StartInherited(Connection& connection) const noexcept {
    for (const uint32 index : inherited_) {
        if (Has(connection.leaving, index)) {
            LeftAt(connection, index) = static_cast<uint16>(nowMs_);
        }
    }
}

void NetInterest::RefreshReach() noexcept {
    for (const uint32 root : stale_) {
        Object& object = objects_[root];
        object.flags = static_cast<uint16>(object.flags & ~uint32{InStale});
        if (object.root != root) {
            continue;
        }

        if ((object.flags & Placed) == 0) {
            grid_.PlaceEverywhere(root);
            continue;
        }

        uint32 widest = 0;
        const double reach = WantedReach(root, widest);
        // 설정이 아니라 구성원의 움직임으로 커진 것이다. 놓쳐도 전체 판정이 잡는다.
        if (reach > ReachOf(root)) {
            AddTo(hurry_, InHurry, root);
        }

        PlaceRoot(root, reach);
    }

    stale_.Clear();
}

double NetInterest::WantedReach(uint32 root, uint32& widest) const noexcept {
    double reach = objects_[root].range;
    widest = root;
    for (uint32 at = objects_[root].next; at != root; at = objects_[at].next) {
        const Object& member = objects_[at];
        if ((member.flags & CountsRange) != 0 && member.range + member.offset > reach) {
            reach = member.range + member.offset;
            widest = at;
        }
    }

    return reach;
}

bool NetInterest::IsReachKnown(uint32 root) const noexcept {
    return (objects_[root].flags & (InStale | InChanged)) == 0 && grid_.Contains(root);
}

bool NetInterest::IsReachCut(uint32 root) const noexcept {
    uint32 widest = 0;
    return objects_[root].root == root && IsReachKnown(root) && !grid_.IsEverywhere(root) &&
           grid_.ReachOf(root) < WantedReach(root, widest);
}

void NetInterest::PlaceRoot(uint32 root, double reach) noexcept {
    const bool wasPlaced = grid_.Contains(root); // 처음 놓는 것은 옮긴 것이 아니다
    cellMoves_ += grid_.Place(root, objects_[root].place, reach) && wasPlaced ? 1 : 0;
}

bool NetInterest::IsFullDue(uint32 number, const Connection& connection,
                            uint64 period) const noexcept {
    return !connection.isJudged || connection.isForced || connection.hasJumped ||
           (pass_ + number) / period != (connection.lastFull + number) / period;
}

void NetInterest::JudgeConnection(uint32 number, Connection& connection, bool isFull,
                                  const NetInterestGates& gates, Judging& judging) const noexcept {
    if (isFull) {
        WantAll(number, connection, gates, judging);
    } else {
        WantInstant(number, connection, gates, judging);
    }

    WantTargets(number, connection, gates, judging);
    if (judging.hasFailed) {
        // 원하는 것을 다 적지 못했다. 이 연결만 끝낸다.
        judging.hasFailed = false;
        connection.hasFailed = true;
        ForgetWanted(judging);
        return;
    }

    // 떠나기를 시작하기 앞에 맞춘다. 뒤에 하면 지금 막 떠나기 시작한 것이 지연 없이 나간다.
    for (const uint32 root : changed_) {
        if (objects_[root].root == root && !Has(judging.wanted, root)) {
            AgreeGroup(number, connection, root, gates);
        }
    }

    AdmitWanted(connection, judging);
    // 자리를 잡지 못했으면 묶음의 bit가 서로 다를 수 있다. 곧 끝날 연결이므로 더 하지 않는다.
    if (isFull && !connection.hasFailed) {
        ReleaseUnwanted(number, connection, gates, judging);
        connection.lastFull = pass_;
        connection.isJudged = true;
        connection.isForced = false;
        connection.hasJumped = false;
    }

    ForgetWanted(judging);
    connection.instantCount = 0;
}

void NetInterest::ForgetWanted(Judging& judging) noexcept {
    for (const uint32 root : judging.roots) {
        Put(judging.wanted, root, false);
    }

    judging.roots.Clear();
}

void NetInterest::Want(Judging& judging, uint32 root) noexcept {
    if (Has(judging.wanted, root) || judging.hasFailed) {
        return;
    }

    // 목록에 넣은 것만 켠다. 다음 연결을 판정하기 앞에 목록을 보고 끈다.
    const auto grown = judging.roots.TryEnsureCapacity(judging.roots.Size() + 1);
    if (!grown || !judging.roots.TryPushBack(root)) {
        judging.hasFailed = true;
        return;
    }

    Put(judging.wanted, root, true);
}

void NetInterest::WantAll(uint32 number, const Connection& connection,
                          const NetInterestGates& gates, Judging& judging) const noexcept {
    for (uint32 at = 0; at < connection.viewCount; ++at) {
        const Span<const Vec3d> view(&connection.views[at], 1);
        judging.candidates += grid_.VisitAround(view[0], [&](uint32 root, bool isInside) noexcept {
            if (!Has(judging.wanted, root) && (isInside || IsInRange(connection, view, root)) &&
                !IsBlocked(number, connection, root, gates)) {
                Want(judging, root);
            }
        });
    }

    grid_.VisitEverywhere([&](uint32 root) noexcept { Want(judging, root); });

    for (usize word = 0; word < connection.owned.Size(); ++word) {
        for (uint64 bits = connection.owned[word]; bits != 0; bits &= bits - 1) {
            const uint32 root =
                objects_[word * WordBits + platform::PlatformMath::CountTrailingZeros64(bits)].root;
            if (root != 0) {
                Want(judging, root);
            }
        }
    }

    for (const uint32 pin : connection.pins) {
        if (pin != 0 && objects_[pin].root != 0) {
            Want(judging, objects_[pin].root);
        }
    }

    // Spatial인 원본은 원한 묶음에서 만난다. 나머지는 여기서 본다.
    for (const Dependency& dependency : dependencies_) {
        if (dependency.source != 0 && (objects_[dependency.source].flags & Spatial) == 0 &&
            IsStaying(number, connection, dependency.source, gates)) {
            BringTarget(number, connection, dependency.target, gates, judging);
        }
    }
}

void NetInterest::WantInstant(uint32 number, const Connection& connection,
                              const NetInterestGates& gates, Judging& judging) const noexcept {
    for (const uint32 unit : instant_) {
        WantOne(number, connection, unit, gates, judging);
    }

    // 한 묶음의 것이 여럿이면 한 번만 본다.
    uint32 seen[MaxOwnInstant] = {};
    for (uint32 at = 0; at < connection.instantCount; ++at) {
        const uint32 index = connection.instant[at];
        const uint32 root = objects_[index].root;
        bool isSeen = false;
        for (uint32 before = 0; before < at; ++before) {
            isSeen = isSeen || (root != 0 && seen[before] == root);
        }

        seen[at] = root;
        if (!isSeen) {
            WantOne(number, connection, index, gates, judging);
        }
    }
}

void NetInterest::WantOne(uint32 number, const Connection& connection, uint32 index,
                          const NetInterestGates& gates, Judging& judging) const noexcept {
    const Object& object = objects_[index];
    if ((object.flags & Live) == 0) {
        return;
    }

    if ((object.flags & Spatial) == 0) {
        if (object.firstOut != 0 && IsStaying(number, connection, index, gates)) {
            BringTargets(number, connection, index, gates, judging);
        }

        return;
    }

    const uint32 root = object.root;
    if (root == 0 || Has(judging.wanted, root)) {
        return;
    }

    if (FindPinned(connection, root) != 0 || FindOwned(connection, root) != 0) {
        Want(judging, root);
        return;
    }

    judging.candidates += grid_.IsEverywhere(root) ? 0 : 1;
    if ((IsInRange(connection, Span<const Vec3d>(connection.views, connection.viewCount), root) ||
         FindBringer(number, connection, root, gates) != 0) &&
        !IsBlocked(number, connection, root, gates)) {
        Want(judging, root);
    }
}

void NetInterest::WantTargets(uint32 number, const Connection& connection,
                              const NetInterestGates& gates, Judging& judging) const noexcept {
    // 더한 것이 뒤에 붙으므로 끝까지 가면 닫힌다. 묶음마다 한 번이라 고리도 끝난다.
    for (usize at = 0; at < judging.roots.Size(); ++at) {
        const uint32 root = judging.roots[at];
        uint32 member = root;
        do {
            if (objects_[member].firstOut != 0 && gates.IsOpen(number, member)) {
                BringTargets(number, connection, member, gates, judging);
            }

            member = objects_[member].next;
        } while (member != root);
    }
}

bool NetInterest::IsStaying(uint32 number, const Connection& connection, uint32 source,
                            const NetInterestGates& gates) noexcept {
    return gates.IsOpen(number, source) &&
           (!Has(connection.leaving, source) || Has(connection.owned, source));
}

void NetInterest::BringTargets(uint32 number, const Connection& connection, uint32 source,
                               const NetInterestGates& gates, Judging& judging) const noexcept {
    for (uint32 at = objects_[source].firstOut; at != 0; at = dependencies_[at].nextOut) {
        BringTarget(number, connection, dependencies_[at].target, gates, judging);
    }
}

void NetInterest::BringTarget(uint32 number, const Connection& connection, uint32 target,
                              const NetInterestGates& gates, Judging& judging) const noexcept {
    const uint32 root = objects_[target].root;
    if (root != 0 && !Has(judging.wanted, root) && gates.IsOpen(number, target) &&
        !IsBlocked(number, connection, root, gates)) {
        Want(judging, root);
    }
}

bool NetInterest::IsKept(const Connection& connection, uint32 root) const noexcept {
    // 바뀐 묶음은 아직 구성원마다 다를 수 있다. 하나라도 가까우면 가깝던 것이다.
    if ((objects_[root].flags & InChanged) != 0) {
        for (uint32 at = objects_[root].next; at != root; at = objects_[at].next) {
            if (Has(connection.close, at)) {
                return true;
            }
        }
    }

    return Has(connection.close, root);
}

bool NetInterest::IsInRange(const Connection& connection, Span<const Vec3d> views,
                            uint32 root) const noexcept {
    if (grid_.IsEverywhere(root)) {
        return true;
    }

    const double scale = IsKept(connection, root) ? NetInterestKeepScale : 1.0;
    const double reach = grid_.ReachOf(root) * scale;
    for (const Vec3d& view : views) {
        if (DistanceSquared(view, grid_.CenterOf(root)) <= reach * reach) {
            return true;
        }
    }

    return false;
}

uint32 NetInterest::FindPinned(const Connection& connection, uint32 root) const noexcept {
    for (const uint32 pin : connection.pins) {
        if (objects_[pin].root == root) {
            return pin;
        }
    }

    return 0;
}

uint32 NetInterest::FindOwned(const Connection& connection, uint32 root) const noexcept {
    uint32 at = root;
    do {
        if (Has(connection.owned, at)) {
            return at;
        }

        at = objects_[at].next;
    } while (at != root);

    return 0;
}

uint32 NetInterest::FindBringer(uint32 number, const Connection& connection, uint32 first,
                                const NetInterestGates& gates, uint32* shut) const noexcept {
    uint32 member = first;
    do {
        for (uint32 at = objects_[member].firstIn; at != 0; at = dependencies_[at].nextIn) {
            // 떠나는 중인 것은 끌어오지 못한다. 묶음이 바뀐 원본은 bit가 아직 정해지지 않았다.
            // 이번에 함께 판정하므로 원하게 되면 스스로 끌어온다.
            const uint32 source = dependencies_[at].source;
            const Object& from = objects_[source];
            const bool isStaying =
                (from.flags & Spatial) == 0
                    ? IsStaying(number, connection, source, gates)
                    : from.root != 0 && (objects_[from.root].flags & InChanged) == 0 &&
                          Has(connection.close, source) && !Has(connection.leaving, source) &&
                          gates.IsOpen(number, source);
            if (isStaying) {
                if (gates.IsOpen(number, member)) {
                    return at;
                }

                if (shut != nullptr && *shut == 0) {
                    *shut = at;
                }
            }
        }

        member = objects_[member].next;
    } while (member != first);

    return 0;
}

bool NetInterest::IsBlocked(uint32 number, const Connection& connection, uint32 root,
                            const NetInterestGates& gates) const noexcept {
    // cellObjects_는 RequiresCell과 같다. 거의 언제나 여기서 끝나므로 객체를 읽지 않는다.
    return Has(cellObjects_, root) && !grid_.IsEverywhere(root) &&
           !gates.HasCells(number, root, IsKept(connection, root));
}

NetInterestWhy NetInterest::Explain(uint32 connection, uint32 index,
                                    const NetInterestGates& gates) const noexcept {
    const Connection& viewer = *connections_[connection - 1];
    const Object& object = objects_[index];
    NetInterestWhy why{.isNear = Has(viewer.close, index), .isLeaving = Has(viewer.leaving, index)};
    // 물려받은 것의 때는 다음 Judge가 적는다.
    if (why.isLeaving && (object.flags & InInherited) == 0) {
        why.leavingMs =
            NetElapsedMs(nowMs_, viewer.marks.Read(index).leftAt[index % NetInterestPageSlots]);
    }

    why.root = object.root;
    if (why.root == 0) {
        return why;
    }

    const uint32 root = why.root;
    why.isPending = !IsReachKnown(root);
    if (why.isPending) {
        return why;
    }

    (void)WantedReach(root, why.widest);
    why.isEverywhere = grid_.IsEverywhere(root);
    why.isKept = IsKept(viewer, root);
    if (!why.isEverywhere) {
        why.reach = grid_.ReachOf(root);
        for (uint32 at = 0; at < viewer.viewCount; ++at) {
            why.distances[at] = Distance(viewer.views[at], grid_.CenterOf(root));
        }
    }

    why.isInRange = IsInRange(viewer, Span<const Vec3d>(viewer.views, viewer.viewCount), root);
    why.owned = FindOwned(viewer, root);
    why.pinned = FindPinned(viewer, root);
    uint32 shut = 0;
    if (const uint32 bringer = FindBringer(connection, viewer, index, gates, &shut); bringer != 0) {
        why.source = dependencies_[bringer].source;
        why.target = dependencies_[bringer].target;
    } else if (shut != 0) {
        why.shutSource = dependencies_[shut].source;
        why.shutTarget = dependencies_[shut].target;
    }

    why.isBlocked = IsBlocked(connection, viewer, root, gates);
    why.isWanted =
        why.owned != 0 || why.pinned != 0 || ((why.isInRange || why.source != 0) && !why.isBlocked);
    return why;
}

uint8 NetInterest::Measure(const Connection& connection, uint32 root) const noexcept {
    if (grid_.IsEverywhere(root) || connection.viewCount == 0) {
        return 0;
    }

    double nearest = DistanceSquared(connection.views[0], grid_.CenterOf(root));
    for (uint32 at = 1; at < connection.viewCount; ++at) {
        nearest = math::Min(nearest, DistanceSquared(connection.views[at], grid_.CenterOf(root)));
    }

    const double distance = math::Sqrt(nearest);
    const double reach = grid_.ReachOf(root);
    if (distance >= reach) {
        return distance > 0.0 ? FarDistance : uint8{0};
    }

    return static_cast<uint8>(distance / reach * FarDistance + 0.5);
}

void NetInterest::AgreeGroup(uint32 number, Connection& connection, uint32 root,
                             const NetInterestGates& gates) const noexcept {
    if (objects_[root].next == root) {
        return;
    }

    // 자리 잡지 않은 구성원은 아직 어느 연결도 받지 않으므로 세지 않는다. 자리 잡지 않은 뿌리는
    // bit가 없어 먼 것으로 센다(7.15절의 표).
    bool isAnyClose = false;
    bool isAnyStaying = false;
    bool isAllClose = true;
    uint32 longest = 0;
    uint32 member = root;
    do {
        if (member == root || IsSettled(member)) {
            const bool isClose = Has(connection.close, member);
            isAnyClose = isAnyClose || isClose;
            isAllClose = isAllClose && isClose;
            if (isClose && !Has(connection.leaving, member)) {
                isAnyStaying = true;
            } else if (isClose) {
                longest = math::Max(longest, NetElapsedMs(nowMs_, LeftAt(connection, member)));
            }
        }

        member = objects_[member].next;
    } while (member != root);

    const bool isStaying = isAnyStaying && !IsBlocked(number, connection, root, gates);
    const bool isLeaving =
        !isAnyStaying && isAnyClose && isAllClose && !IsBlocked(number, connection, root, gates);
    const bool isClose = isStaying || isLeaving;
    if (isClose && !TryTakeGroup(connection, root)) {
        return;
    }

    do {
        if (Has(connection.close, member) != isClose) {
            Put(connection.close, member, isClose);
            Put(connection.marked, member, true);
        }

        if (isClose) {
            Put(connection.leaving, member, isLeaving);
            LeftAt(connection, member) = static_cast<uint16>(nowMs_ - longest);
            DistanceAt(connection, member) = FarDistance;
        } else {
            PutFar(connection, member);
        }

        member = objects_[member].next;
    } while (member != root);
}

void NetInterest::AdmitWanted(Connection& connection, const Judging& judging) const noexcept {
    for (const uint32 root : judging.roots) {
        if (!TryTakeGroup(connection, root)) {
            return;
        }

        const uint8 distance = Measure(connection, root);
        uint32 member = root;
        do {
            if (!Has(connection.close, member)) {
                Put(connection.close, member, true);
                Put(connection.marked, member, true);
            }

            Put(connection.leaving, member, false);
            DistanceAt(connection, member) = distance;
            member = objects_[member].next;
        } while (member != root);
    }
}

void NetInterest::ReleaseUnwanted(uint32 number, Connection& connection,
                                  const NetInterestGates& gates,
                                  const Judging& judging) const noexcept {
    for (usize word = 0; word < connection.close.Size(); ++word) {
        for (uint64 bits = connection.close[word]; bits != 0; bits &= bits - 1) {
            const uint32 index = static_cast<uint32>(word * WordBits) +
                                 platform::PlatformMath::CountTrailingZeros64(bits);
            // 표와 들이기를 지난 묶음은 bit가 모두 같으므로 뿌리를 만났을 때 한 번에 한다. 묶음이
            // 없는 것은 판정하지 않는다. 끝내는 중이거나 묶음을 다시 구하지 못했다.
            if (objects_[index].root == index && !Has(judging.wanted, index)) {
                ReleaseGroup(number, connection, index, gates);
            }
        }
    }
}

void NetInterest::ReleaseGroup(uint32 number, Connection& connection, uint32 root,
                               const NetInterestGates& gates) const noexcept {
    const bool isLeaving = Has(connection.leaving, root);
    const uint16 leftAt = isLeaving ? LeftAt(connection, root) : static_cast<uint16>(nowMs_);
    // 바닥이 없는 연결에는 지연을 주지 않는다. 떨어지는 것이 보인다.
    const bool isOut = NetElapsedMs(nowMs_, leftAt) >= settings_.leaveDelayMs ||
                       IsBlocked(number, connection, root, gates);
    uint32 member = root;
    do {
        if (isOut) {
            PutFar(connection, member);
            Put(connection.marked, member, true);
        } else {
            Put(connection.close, member, true);
            Put(connection.leaving, member, true);
            LeftAt(connection, member) = leftAt;
            DistanceAt(connection, member) = FarDistance;
        }

        member = objects_[member].next;
    } while (member != root);
}

} // namespace rocks::net
