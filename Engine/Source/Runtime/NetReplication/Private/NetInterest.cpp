#include <NetReplication/NetInterest.h>

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

namespace {

// 이보다 작은 움직임으로는 묶음의 반경이 달라지지 않는다(cm).
constexpr double OffsetStep = 100.0;
constexpr uint32 MaxRefineMs = 1'000;
// 떠나기 시작한 때를 16 bit로 적으므로 그 절반보다 짧아야 한다.
constexpr uint32 MaxLeaveDelayMs = 30'000;
constexpr uint32 MaxCellWaitMs = 600'000;

} // namespace

NetInterest::Connection::Connection() noexcept
    : close(NetAllocator()), leaving(NetAllocator()), marked(NetAllocator()),
      owned(NetAllocator()) {
}

NetInterest::NetInterest() noexcept
    : objects_(NetAllocator()), dependencies_(NetAllocator()), cellObjects_(NetAllocator()),
      connections_(NetAllocator()), stale_(NetAllocator()), changed_(NetAllocator()),
      must_(NetAllocator()), hurry_(NetAllocator()), ungrouped_(NetAllocator()),
      inherited_(NetAllocator()), newRoots_(NetAllocator()), instant_(NetAllocator()),
      judging_(NetAllocator()) {
}

NetInterest::Judging::Judging() noexcept : wanted(NetAllocator()), roots(NetAllocator()) {
}

NetInterest::~NetInterest() = default;

NetInterest::Connection* NetInterest::ConnectionOf(uint32 number) noexcept {
    return number != 0 && number <= connections_.Size() ? connections_[number - 1].Get() : nullptr;
}

const NetInterest::Connection* NetInterest::ConnectionOf(uint32 number) const noexcept {
    return number != 0 && number <= connections_.Size() ? connections_[number - 1].Get() : nullptr;
}

void NetInterest::SetSettings(const NetInterestSettings& settings) noexcept {
    const bool isResized = settings.cellSize != settings_.cellSize;
    settings_ = settings;
    settings_.refineMs = math::Min(settings.refineMs, MaxRefineMs);
    settings_.leaveDelayMs = math::Min(settings.leaveDelayMs, MaxLeaveDelayMs);
    settings_.cellWaitMs = math::Min(settings.cellWaitMs, MaxCellWaitMs);
    if (!isResized) {
        return;
    }

    grid_.SetCellSize(settings.cellSize);
    // 앞의 칸에 맞게 줄였던 반경이 있을 수 있다.
    for (uint32 index = 1; index < count_; ++index) {
        if (objects_[index].root == index) {
            AddTo(stale_, InStale, index);
        }
    }
}

Result<void> NetInterest::TryCoverConnection(Connection& connection, uint32 count) noexcept {
    const usize words = (usize{count} + WordBits - 1) / WordBits;
    for (Array<uint64>* bits :
         {&connection.close, &connection.leaving, &connection.marked, &connection.owned}) {
        if (auto grown = NetTryGrowTo(*bits, words); !grown) {
            return grown;
        }
    }

    return connection.marks.TryCover(count);
}

Result<void> NetInterest::TryCover(uint32 count) noexcept {
    if (count <= count_) {
        return Result<void>::Success();
    }

    if (auto covered = grid_.TryCover(count); !covered) {
        return covered;
    }

    if (auto grown = NetTryGrowTo(objects_, count); !grown) {
        return grown;
    }

    // 목록에는 객체마다 한 번만 든다. 여기서 자리를 잡아 두면 넣는 것이 실패하지 않는다.
    for (Array<uint32>* list :
         {&stale_, &changed_, &must_, &hurry_, &ungrouped_, &inherited_, &newRoots_, &instant_}) {
        if (auto reserved = list->TryReserve(count); !reserved) {
            return reserved;
        }
    }

    if (auto grown = NetTryGrowTo(cellObjects_, (usize{count} + WordBits - 1) / WordBits); !grown) {
        return grown;
    }

    if (auto reserved = TryReserveJudges(1); !reserved) {
        return reserved;
    }

    for (UniquePtr<Judging>& judging : judging_) {
        if (auto covered = TryCoverJudging(*judging, count); !covered) {
            return covered;
        }
    }

    for (UniquePtr<Connection>& connection : connections_) {
        if (connection != nullptr) {
            if (auto covered = TryCoverConnection(*connection, count); !covered) {
                return covered;
            }
        }
    }

    count_ = count;
    return Result<void>::Success();
}

Result<void> NetInterest::TryAddConnection(uint32 number) noexcept {
    ROCKS_ASSERT(number != 0 && ConnectionOf(number) == nullptr);
    if (auto reserved = TryReserveJudges(1); !reserved) {
        return reserved;
    }

    if (auto grown = NetTryGrowTo(connections_, number); !grown) {
        return grown;
    }

    auto made = UniquePtr<Connection>::TryMake(NetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto covered = TryCoverConnection(*made.Value(), count_); !covered) {
        return covered;
    }

    made.Value()->marks.LimitChunks(pageChunks_);
    if (auto reserved = made.Value()->marks.TryReserve(); !reserved) {
        return reserved;
    }

    connections_[number - 1] = Move(made.Value());
    return Result<void>::Success();
}

bool NetInterest::HasFailed(uint32 number) const noexcept {
    const Connection* connection = ConnectionOf(number);
    return connection != nullptr && connection->hasFailed;
}

bool NetInterest::IsTableFull(uint32 number) const noexcept {
    const Connection* connection = ConnectionOf(number);
    return connection != nullptr && connection->isTableFull;
}

void NetInterest::LimitPages(uint32 chunks) noexcept {
    pageChunks_ = chunks;
    for (UniquePtr<Connection>& connection : connections_) {
        if (connection != nullptr) {
            connection->marks.LimitChunks(chunks);
        }
    }
}

void NetInterest::ReleasePages() noexcept {
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection == nullptr) {
            continue;
        }

        connection->marks.ReleaseIdle(
            [&](const Marks&, uint32 first) noexcept { return IsPageIdle(*connection, first); });
    }
}

bool NetInterest::IsPageIdle(const Connection& connection, uint32 first) noexcept {
    const uint64 bits = connection.close[first / WordBits] | connection.leaving[first / WordBits];
    return (bits >> (first % WordBits) & ((uint64{1} << NetInterestPageSlots) - 1)) == 0;
}

bool NetInterest::ArePagesRight(uint32 number) const noexcept {
    const Connection& connection = *ConnectionOf(number);
    if (connection.hasFailed) {
        return true;
    }

    bool isRight = true;
    for (uint32 first = 0; first < count_; first += NetInterestPageSlots) {
        const bool isIdle = IsPageIdle(connection, first);
        isRight =
            isRight && (isIdle ? !connection.marks.Has(first) || connection.marks.IsNoted(first)
                               : connection.marks.Has(first));
    }

    return isRight;
}

bool NetInterest::TryTake(Connection& connection, uint32 index) noexcept {
    const bool isTaken = connection.marks.TryTake(index) != nullptr;
    if (!isTaken && !connection.hasFailed) {
        connection.hasFailed = true;
        connection.isTableFull = connection.marks.IsFull();
    }

    return isTaken;
}

bool NetInterest::TryTakeGroup(Connection& connection, uint32 root) const noexcept {
    bool isTaken = true;
    uint32 member = root;
    do {
        isTaken = TryTake(connection, member) && isTaken;
        member = objects_[member].next;
    } while (member != root && isTaken);

    return isTaken;
}

void NetInterest::PutFar(Connection& connection, uint32 index) noexcept {
    Put(connection.close, index, false);
    Put(connection.leaving, index, false);
    connection.marks.NoteIdle(index);
}

usize NetInterest::ConnectionBytes(uint32 number) const noexcept {
    const Connection* connection = ConnectionOf(number);
    if (connection == nullptr) {
        return 0;
    }

    const usize words = connection->close.Capacity() + connection->leaving.Capacity() +
                        connection->marked.Capacity() + connection->owned.Capacity();
    return sizeof(Connection) + words * sizeof(uint64) + connection->marks.MemoryBytes();
}

usize NetInterest::ObjectBytes() const noexcept {
    const usize listed = stale_.Capacity() + changed_.Capacity() + must_.Capacity() +
                         hurry_.Capacity() + ungrouped_.Capacity() + inherited_.Capacity() +
                         newRoots_.Capacity() + instant_.Capacity();
    usize bytes =
        objects_.Capacity() * sizeof(Object) + dependencies_.Capacity() * sizeof(Dependency) +
        cellObjects_.Capacity() * sizeof(uint64) + listed * sizeof(uint32) + grid_.MemoryBytes();
    for (const UniquePtr<Judging>& judging : judging_) {
        bytes += sizeof(Judging) + judging->wanted.Capacity() * sizeof(uint64) +
                 judging->roots.Capacity() * sizeof(uint32);
    }

    return bytes;
}

void NetInterest::RemoveConnection(uint32 number) noexcept {
    Connection* connection = ConnectionOf(number);
    if (connection == nullptr) {
        return;
    }

    // 번호를 받은 다음 접속이 소유자로 남지 않게 한다.
    for (usize word = 0; word < connection->owned.Size(); ++word) {
        for (uint64 bits = connection->owned[word]; bits != 0; bits &= bits - 1) {
            objects_[word * WordBits + platform::PlatformMath::CountTrailingZeros64(bits)].owner =
                0;
        }
    }

    connections_[number - 1].Reset();
}

void NetInterest::AddTo(Array<uint32>& list, Flags flag, uint32 index) noexcept {
    uint16& flags = objects_[index].flags;
    // VisitUngrouped와 VisitNewRoots가 도는 목록에 넣으면 끝에서 비울 때 사라진다.
    ROCKS_ASSERT(flag != visiting_);
    if ((flags & flag) != 0) {
        return;
    }

    ROCKS_ASSERT(list.Size() < count_);

    flags = static_cast<uint16>(flags | flag);
    [[maybe_unused]] const auto added = list.TryPushBack(index);
    ROCKS_ASSERT(static_cast<bool>(added));
}

void NetInterest::AddInstant(Connection& connection, uint32 index) noexcept {
    for (uint32 at = 0; at < math::Min(connection.instantCount, MaxOwnInstant); ++at) {
        if (connection.instant[at] == index) {
            return;
        }
    }

    if (connection.instantCount < MaxOwnInstant) {
        connection.instant[connection.instantCount++] = index;
    } else {
        connection.instantCount = MaxOwnInstant + 1;
    }
}

void NetInterest::Fill(uint32 index, bool isSpatial) noexcept {
    ROCKS_ASSERT(index != 0 && index < count_ && !IsLive(index));
    // 목록에 남은 앞 객체의 번호는 이 객체의 것이 된다. 표시를 지우면 같은 번호가 두 번 든다.
    Object& object = objects_[index];
    const uint16 listed = object.flags & ListFlags;
    object = Object{};
    object.prev = index;
    object.next = index;
    object.flags =
        static_cast<uint16>(listed | Live | CountsRange | (isSpatial ? Spatial : uint16{0}));
    ++unjudged_;

    for (UniquePtr<Connection>& connection : connections_) {
        if (connection == nullptr) {
            continue;
        }

        PutFar(*connection, index);
        Put(connection->marked, index, false);
        Put(connection->owned, index, false);
        for (uint32& pin : connection->pins) {
            pin = pin == index ? 0 : pin;
        }
    }

    if (isSpatial) {
        AddTo(must_, InMust, index);
    }
}

void NetInterest::Drop(uint32 index) noexcept {
    if (!IsLive(index)) {
        return;
    }

    LeaveGroup(index);
    PutRequiresCell(index, false);
    Object& object = objects_[index];
    while (object.firstOut != 0) {
        RemoveDependencyAt(object.firstOut);
    }

    while (object.firstIn != 0) {
        RemoveDependencyAt(object.firstIn);
    }

    if (!IsJudged(index)) {
        --unjudged_;
    }

    object.flags = static_cast<uint16>(object.flags & ~Live);
}

void NetInterest::PutRejudged(uint32 index, bool isRejudged) noexcept {
    uint16& flags = objects_[index].flags;
    if (((flags & Rejudged) != 0) == isRejudged) {
        return;
    }

    ROCKS_ASSERT((flags & Settled) != 0);
    flags = static_cast<uint16>(flags ^ Rejudged);
    unjudged_ = isRejudged ? unjudged_ + 1 : unjudged_ - 1;
}

void NetInterest::SetSpatial(uint32 index, bool isSpatial) noexcept {
    ROCKS_ASSERT(IsLive(index));
    Object& object = objects_[index];
    if (((object.flags & Spatial) != 0) == isSpatial) {
        return;
    }

    LeaveGroup(index);
    object.flags = static_cast<uint16>(object.flags ^ Spatial);
    PutRejudged(index, isSpatial && IsSettled(index));

    AddTo(must_, InMust, index);
    if (!isSpatial) {
        for (UniquePtr<Connection>& connection : connections_) {
            if (connection != nullptr) {
                PutFar(*connection, index);
            }
        }
    }
}

void NetInterest::Inherit(uint32 connection, uint32 index) noexcept {
    ROCKS_ASSERT((objects_[index].flags & Spatial) != 0);
    Connection* receiver = ConnectionOf(connection);
    if (receiver == nullptr || !receiver->isJudged || !IsSettled(index) ||
        !TryTake(*receiver, index)) {
        return;
    }

    Put(receiver->close, index, true);
    Put(receiver->leaving, index, true);
    Put(receiver->marked, index, true);
    DistanceAt(*receiver, index) = FarDistance;
    AddTo(inherited_, InInherited, index); // 때는 다음 Judge가 적는다
    if (const uint32 root = objects_[index].root; root != 0) {
        NoteGroup(root); // 한 묶음의 bit가 갈렸다
    }
}

void NetInterest::NoteGroup(uint32 root) noexcept {
    AddTo(stale_, InStale, root);
    AddTo(changed_, InChanged, root);
    AddTo(must_, InMust, root);
}

void NetInterest::MakeRoot(uint32 index) noexcept {
    ROCKS_ASSERT(objects_[index].root == 0 && objects_[index].next == index);
    objects_[index].root = index;
    objects_[index].offset = 0.0;
    AddTo(newRoots_, InNewRoots, index);
    NoteGroup(index);
}

void NetInterest::LeaveGroup(uint32 index) noexcept {
    Object& object = objects_[index];
    const uint32 root = object.root;
    if (root == 0) {
        return;
    }

    if (root == index) {
        grid_.Remove(index);
        for (uint32 at = object.next; at != index;) {
            Object& member = objects_[at];
            const uint32 next = member.next;
            member.root = 0;
            member.prev = at;
            member.next = at;
            AddTo(ungrouped_, InUngrouped, at);
            at = next;
        }
    } else {
        objects_[object.prev].next = object.next;
        objects_[object.next].prev = object.prev;
        NoteGroup(root);
    }

    object.root = 0;
    object.prev = index;
    object.next = index;
}

void NetInterest::SetRoot(uint32 index, uint32 root) noexcept {
    ROCKS_ASSERT(IsLive(index) && (objects_[index].flags & Spatial) != 0);
    if (objects_[index].root == root) {
        return;
    }

    if (root == 0 || root == index) {
        LeaveGroup(index);
        if (root == index) {
            MakeRoot(index);
        }

        return;
    }

    ROCKS_ASSERT(IsLive(root) && (objects_[root].flags & Spatial) != 0);
    if (objects_[root].root != root) {
        LeaveGroup(root);
        MakeRoot(root);
    }

    if (objects_[index].root != index) {
        LeaveGroup(index);
    } else {
        grid_.Remove(index);
    }

    // index의 고리(혼자면 자기 하나)를 root의 고리에 통째로 끼운다.
    uint32 at = index;
    do {
        objects_[at].root = root;
        at = objects_[at].next;
    } while (at != index);

    const uint32 last = objects_[index].prev;
    const uint32 after = objects_[root].next;
    objects_[root].next = index;
    objects_[index].prev = root;
    objects_[last].next = after;
    objects_[after].prev = last;
    NoteGroup(root);
}

bool NetInterest::SetPlace(uint32 index, const Vec3d& place, bool isTeleport) noexcept {
    ROCKS_ASSERT(IsLive(index));
    if (!place.IsFinite()) {
        return false;
    }

    Object& object = objects_[index];
    const double moved = DistanceSquared(object.place, place);
    const bool isFirst = (object.flags & Placed) == 0;
    object.place = place;
    object.flags = static_cast<uint16>(object.flags | Placed);
    if (object.root != index) {
        return true;
    }

    if (isFirst || !grid_.Contains(index) || grid_.IsEverywhere(index)) {
        AddTo(stale_, InStale, index);
        return true;
    }

    const double reach = grid_.ReachOf(index);
    const double hurry = reach * HurryShare;
    if (isTeleport || moved > hurry * hurry) {
        AddTo(hurry_, InHurry, index);
    }

    PlaceRoot(index, reach);
    return true;
}

void NetInterest::ClearPlace(uint32 index) noexcept {
    Object& object = objects_[index];
    ROCKS_ASSERT((object.flags & (Live | Spatial)) == Live);
    object.flags = static_cast<uint16>(object.flags & ~uint32{Placed});
}

void NetInterest::SetRange(uint32 index, double range, bool counts) noexcept {
    ROCKS_ASSERT(IsLive(index) && math::IsFinite(range) && range >= 0.0);
    Object& object = objects_[index];
    if (object.range == range && ((object.flags & CountsRange) != 0) == counts) {
        return;
    }

    object.range = range;
    object.flags = static_cast<uint16>(counts ? object.flags | CountsRange
                                              : object.flags & ~uint32{CountsRange});
    if (object.root != 0) {
        AddTo(stale_, InStale, object.root);
        AddTo(must_, InMust, object.root);
    }
}

void NetInterest::SetRequiresCell(uint32 index, bool isRequired) noexcept {
    ROCKS_ASSERT(IsLive(index));
    if (((objects_[index].flags & RequiresCell) != 0) != isRequired) {
        PutRequiresCell(index, isRequired);
        AddTo(must_, InMust, index);
    }
}

void NetInterest::PutRequiresCell(uint32 index, bool isRequired) noexcept {
    uint16& flags = objects_[index].flags;
    if (((flags & RequiresCell) != 0) == isRequired) {
        return;
    }

    flags = static_cast<uint16>((flags ^ RequiresCell) & ~uint32{AwaitsCells});
    Put(cellObjects_, index, isRequired);
    cellObjectCount_ = isRequired ? cellObjectCount_ + 1 : cellObjectCount_ - 1;
}

void NetInterest::SetAwaitsCells(uint32 root, bool isAwaiting) noexcept {
    uint16& flags = objects_[root].flags;
    ROCKS_ASSERT((flags & RequiresCell) != 0);
    if (((flags & AwaitsCells) != 0) == isAwaiting) {
        return;
    }

    flags = static_cast<uint16>(flags ^ AwaitsCells);
    if (!isAwaiting) {
        AddTo(must_, InMust, root);
    }
}

void NetInterest::NoteMemberMoved(uint32 index) noexcept {
    const uint32 root = objects_[index].root;
    if (root != 0 && root != index) {
        AddTo(stale_, InStale, root);
    }
}

void NetInterest::NoteScale(uint32 root, const Vec3d& scale) noexcept {
    Object& object = objects_[root];
    if (object.scale != scale) {
        object.scale = scale;
        if (HasMembers(root)) {
            AddTo(stale_, InStale, root);
        }
    }
}

void NetInterest::SetOffset(uint32 index, double offset) noexcept {
    objects_[index].offset =
        math::IsFinite(offset) && offset > 0.0 ? math::Ceil(offset / OffsetStep) * OffsetStep : 0.0;
}

void NetInterest::SetOwner(uint32 index, uint32 connection) noexcept {
    ROCKS_ASSERT(IsLive(index));
    Object& object = objects_[index];
    if (Connection* before = ConnectionOf(object.owner); before != nullptr) {
        Put(before->owned, index, false);
    }

    Connection* owner = ConnectionOf(connection);
    if (owner != nullptr) {
        Put(owner->owned, index, true);
        if (object.owner != connection) {
            AddInstant(*owner, index);
        }
    }

    object.owner = owner != nullptr ? connection : 0;
}

void NetInterest::SetViews(uint32 connection, Span<const Vec3d> views) noexcept {
    Connection* viewer = ConnectionOf(connection);
    ROCKS_ASSERT(viewer != nullptr);
    Vec3d next[NetMaxInterestViews];
    uint32 count = 0;
    bool isJump = false;
    for (const Vec3d& view : views) {
        if (count == NetMaxInterestViews || !view.IsFinite()) {
            continue;
        }

        bool isNew = true;
        for (uint32 at = 0; at < viewer->viewCount; ++at) {
            isNew = isNew && DistanceSquared(viewer->views[at], view) > ViewJump * ViewJump;
        }

        isJump = isJump || isNew;
        next[count++] = view;
    }

    viewer->hasJumped = viewer->hasJumped || isJump;
    for (uint32 at = 0; at < count; ++at) {
        viewer->views[at] = next[at];
    }

    viewer->viewCount = count;
}

void NetInterest::SetPins(uint32 connection, Span<const uint32> objects) noexcept {
    Connection* viewer = ConnectionOf(connection);
    ROCKS_ASSERT(viewer != nullptr && objects.Size() <= NetMaxInterestPins);
    uint32 next[NetMaxInterestPins] = {};
    uint32 count = 0;
    for (const uint32 object : objects) {
        if (object == 0 || object >= count_ || count == NetMaxInterestPins) {
            continue;
        }

        bool isNew = true;
        for (const uint32 pin : viewer->pins) {
            isNew = isNew && pin != object;
        }

        if (isNew) {
            AddInstant(*viewer, object);
        }

        next[count++] = object;
    }

    for (uint32 at = 0; at < NetMaxInterestPins; ++at) {
        viewer->pins[at] = next[at];
    }
}

uint32 NetInterest::FindDependency(uint32 source, uint32 target) const noexcept {
    uint32 at = objects_[source].firstOut;
    while (at != 0 && dependencies_[at].target != target) {
        at = dependencies_[at].nextOut;
    }

    return at;
}

Result<void> NetInterest::TryAddDependency(uint32 source, uint32 target) noexcept {
    ROCKS_ASSERT(IsLive(source) && IsLive(target));
    uint32 count = 0;
    for (uint32 at = objects_[source].firstOut; at != 0; at = dependencies_[at].nextOut) {
        if (dependencies_[at].target == target) {
            return Result<void>::Success();
        }

        ++count;
    }

    if (count >= NetMaxInterestTargets) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    uint32 made = freeDependency_;
    if (made != 0) {
        freeDependency_ = dependencies_[made].nextOut;
    } else {
        made = math::Max(static_cast<uint32>(dependencies_.Size()), uint32{1});
        if (auto grown = dependencies_.TryEnsureCapacity(usize{made} + 1); !grown) {
            return grown;
        }

        if (auto grown = dependencies_.TryResize(usize{made} + 1); !grown) {
            return grown;
        }
    }

    Object& from = objects_[source];
    Object& to = objects_[target];
    dependencies_[made] = Dependency{
        .source = source, .target = target, .nextOut = from.firstOut, .nextIn = to.firstIn};
    if (to.firstIn != 0) {
        dependencies_[to.firstIn].prevIn = made;
    }

    from.firstOut = made;
    to.firstIn = made;
    AddTo(must_, InMust, source);
    return Result<void>::Success();
}

void NetInterest::RemoveDependency(uint32 source, uint32 target) noexcept {
    if (const uint32 found = FindDependency(source, target); found != 0) {
        RemoveDependencyAt(found);
    }
}

void NetInterest::RemoveDependencyAt(uint32 dependency) noexcept {
    const Dependency removed = dependencies_[dependency];
    uint32* link = &objects_[removed.source].firstOut;
    while (*link != dependency) {
        link = &dependencies_[*link].nextOut;
    }

    *link = removed.nextOut;
    if (removed.prevIn != 0) {
        dependencies_[removed.prevIn].nextIn = removed.nextIn;
    } else {
        objects_[removed.target].firstIn = removed.nextIn;
    }

    if (removed.nextIn != 0) {
        dependencies_[removed.nextIn].prevIn = removed.prevIn;
    }

    dependencies_[dependency] = Dependency{.nextOut = freeDependency_};
    freeDependency_ = dependency;
}

void NetInterest::NoteOpened(uint32 connection, uint32 index) const noexcept {
    if (ConnectionOf(connection) != nullptr && IsLive(index) &&
        (objects_[index].firstOut != 0 || objects_[index].firstIn != 0)) {
        AddInstant(*connections_[connection - 1], index);
    }
}

void NetInterest::ForceFull(uint32 connection) noexcept {
    if (Connection* receiver = ConnectionOf(connection); receiver != nullptr) {
        receiver->isForced = true;
    }
}

void NetInterest::Rejudge(uint32 index) noexcept {
    ROCKS_ASSERT(IsLive(index));
    if (IsSettled(index)) {
        PutRejudged(index, true);
    }
}

void NetInterest::SetHeld(uint32 index, bool isHeld) noexcept {
    uint16& flags = objects_[index].flags;
    flags = static_cast<uint16>(isHeld ? flags | Held : flags & ~uint32{Held});
}

void NetInterest::Mark(uint32 connection, uint32 index) const noexcept {
    Put(connections_[connection - 1]->marked, index, true);
}

void NetInterest::SetLeaving(uint32 connection, uint32 index, bool isLeaving,
                             uint64 sinceMs) const noexcept {
    ROCKS_ASSERT((objects_[index].flags & Spatial) == 0);
    Connection& receiver = *connections_[connection - 1];
    if (!isLeaving) {
        PutFar(receiver, index);
    } else if (TryTake(receiver, index)) {
        Put(receiver.leaving, index, true);
        LeftAt(receiver, index) = static_cast<uint16>(sinceMs);
    }
}

bool NetInterest::HasLeft(uint32 connection, uint32 index, uint64 nowMs) const noexcept {
    const Connection& receiver = *connections_[connection - 1];
    return Has(receiver.leaving, index) &&
           NetElapsedMs(nowMs, receiver.marks.Read(index).leftAt[index % NetInterestPageSlots]) >=
               settings_.leaveDelayMs;
}

void NetInterest::CopyLeaving(uint32 connection, uint32 from, uint32 to) const noexcept {
    Connection& receiver = *connections_[connection - 1];
    if (!Has(receiver.leaving, from)) {
        PutFar(receiver, to);
    } else if (TryTake(receiver, to)) {
        Put(receiver.leaving, to, true);
        LeftAt(receiver, to) = LeftAt(receiver, from);
    }
}

void NetInterest::EndPass() noexcept {
    if (unjudged_ == 0) {
        return;
    }

    uint32 left = 0;
    for (uint32 index = 1; index < count_; ++index) {
        Object& object = objects_[index];
        if ((object.flags & Live) == 0 || IsJudged(index)) {
            continue;
        }

        // 묶음이 없거나, Judge 뒤에 등록하거나 묶었거나, 셀을 모르는 Spatial은 판정받지 못했다.
        const uint32 root = object.root;
        const bool isDone = (object.flags & Spatial) == 0
                                ? (object.flags & Held) == 0
                                : root != 0 &&
                                      ((object.flags | objects_[root].flags) & InMust) == 0 &&
                                      (objects_[root].flags & AwaitsCells) == 0;
        if (isDone) {
            object.flags = static_cast<uint16>((object.flags | Settled) & ~uint32{Rejudged});
            --unjudged_;
        } else {
            ++left;
        }
    }

    ROCKS_ASSERT(left == unjudged_);
}

double NetInterest::ReachOf(uint32 root) const noexcept {
    return grid_.Contains(root) && !grid_.IsEverywhere(root) ? grid_.ReachOf(root) : 0.0;
}

} // namespace rocks::net
