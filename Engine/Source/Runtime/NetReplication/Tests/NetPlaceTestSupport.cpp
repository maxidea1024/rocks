#include "NetPlaceTestSupport.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::net::test {

using namespace reflection_fixture;

namespace {

// 부분 2의 spare.count다. 조각의 번호와 겹치지 않는다.
constexpr int32 LimbNumber = -1;
constexpr int32 Attached = 1;
constexpr int32 WithFinal = 2;
constexpr int32 ValueScale = 4;

NetClientReplicationDesc PlacedDesc() noexcept {
    NetClientReplicationDesc desc;
    desc.placementType = TypeIdOf<ReplicatedPlace>();
    desc.partPlacementType = TypeIdOf<ReplicatedPlace>();
    return desc;
}

} // namespace

PlaceRig::PlaceRig(ReplicationTypes& types, Allocator* objects,
                   const NetServerReplicationDesc& desc) noexcept
    : server(types, desc), client(types, PlacedDesc(), objects), trace(types.allocator),
      served_(types.allocator), copies_(types.allocator), servedPieces_(types.allocator),
      pieceCopies_(types.allocator), plains_(types.allocator) {
    auto added = server.replication.AddConnection(0);
    REQUIRE(added);
    connection = added.Value();
    client.host.placement = this;
    client.host.firstPart = TypeIdOf<Refs>();
    client.host.otherParts = TypeIdOf<Links>();
    client.host.onCallUser = this;
    client.host.onCall = &OnHost;
}

PlaceRig::~PlaceRig() {
    client.host.onCall = nullptr;
}

uint32 PlaceRig::Add(uint32 parent, int32 value, const NetObjectOrigin& origin) noexcept {
    Served served;
    served.root = server.Make<Writer>();
    served.place = server.Make<Refs>();
    served.limb = server.Make<Links>();
    server.Get(served.limb).spare.count = LimbNumber;
    server.Mark(served.limb.Handle(), "spare");
    CHECK(served_.TryPushBack(rocks::Move(served)));
    CHECK(copies_.TryPushBack(Copy{}));
    const auto label = static_cast<uint32>(served_.Size());
    // 첫 값도 갱신과 같은 길로 적는다.
    Move(label, parent, value);
    Served& made = served_[label - 1];
    const NetBasePart parts[] = {{.object = made.place.Handle()}, {.object = made.limb.Handle()}};
    auto id = server.replication.Register(
        {.root = made.root.Handle(), .subobjects = parts, .origin = origin}, server.context);
    CHECK(id);
    made.id = id ? id.Value() : NetObjectId{};
    return label;
}

void PlaceRig::Move(uint32 label, uint32 parent, int32 value, bool onLimb) noexcept {
    MoveTo(label, PlaceSpot{.parent = parent, .value = value}, onLimb);
}

void PlaceRig::MoveTo(uint32 label, const PlaceSpot& spot, bool onLimb) noexcept {
    Served& served = served_[label - 1];
    served.spot = spot;
    served.onLimb = onLimb;
    Publish(label);
}

void PlaceRig::Publish(uint32 label) noexcept {
    Served& served = served_[label - 1];
    Refs& refs = server.Get(served.place);
    const uint32 parent = served.spot.parent;
    refs.spot.parents.Clear();
    if (parent != 0) {
        CHECK(refs.spot.parents.TryPushBack(
            WeakObjectRef<Object>(served_[parent - 1].root.Handle())));
    }

    if (served.onLimb) {
        CHECK(refs.spot.parents.TryPushBack(
            WeakObjectRef<Object>(served_[parent - 1].limb.Handle())));
    } else if (served.spot.piece != 0) {
        CHECK(refs.spot.parents.TryPushBack(
            WeakObjectRef<Object>(servedPieces_[served.spot.piece - 1].part.Handle())));
    }

    refs.spot.count = served.spot.value * ValueScale + (parent != 0 ? Attached : 0) +
                      (served.withFinal ? WithFinal : 0);
    server.Mark(served.place.Handle(), "spot");
}

void PlaceRig::SetSpeed(uint32 label, int32 speed) noexcept {
    CHECK(server.Get(served_[label - 1].root).SetSpeed(speed));
}

void PlaceRig::Link(uint32 label, uint32 target) noexcept {
    const Served& served = served_[label - 1];
    CHECK(server.registry.SetReference(server.access, served.limb.Handle(),
                                       server.Get(served.limb).target,
                                       served_[target - 1].root.Handle()));
    server.Mark(served.limb.Handle(), "target");
}

void PlaceRig::Pause(uint32 label) noexcept {
    CHECK(server.replication.SetFilter(IdOf(label), NetObjectFilter::OwnerOnly, true));
}

ObjectHandle PlaceRig::PartOf(uint32 label, usize part) const noexcept {
    return client.replication.Store().Object(client.replication.StateOf(IdOf(label), part));
}

void PlaceRig::Stop(uint32 label, bool withFinal) noexcept {
    served_[label - 1].withFinal = withFinal;
    Publish(label);
    server.replication.StopReplication(IdOf(label), server.context);
}

void PlaceRig::Destroy(uint32 label) noexcept {
    server.replication.Unregister(IdOf(label));
}

void PlaceRig::Write(TestPacket& packet) noexcept {
    server.Pass();
    WritePacket(server, connection, packet, NetMaxBodyBytes);
}

ErrorCode PlaceRig::Read(const TestPacket& packet) noexcept {
    if (packet.bytes == 0) {
        return ErrorCode::None;
    }

    const ErrorCode error = ReadPacket(client, packet.Body());
    Resolve(server, connection, packet, error == ErrorCode::None);
    return error;
}

void PlaceRig::Lose(const TestPacket& packet) noexcept {
    if (packet.bytes != 0) {
        Resolve(server, connection, packet, false);
    }
}

ErrorCode PlaceRig::Exchange() noexcept {
    TestPacket packet;
    Write(packet);
    CHECK(!packet.more);
    return Read(packet);
}

void PlaceRig::Settle() noexcept {
    // 여러 패킷에 나뉘어도 된다.
    for (uint32 round = 0; round < 12; ++round) {
        TestPacket packet;
        Write(packet);
        CHECK(Read(packet) == ErrorCode::None);
    }

    CHECK(server.replication.IsSettled(connection));
}

usize PlaceRig::Apply(uint64 ms) noexcept {
    constexpr uint64 StepMs = 200;
    for (; ms > StepMs; ms -= StepMs) {
        (void)ApplyAfterStall(StepMs);
    }

    return ApplyAfterStall(ms);
}

usize PlaceRig::ApplyAfterStall(uint64 ms) noexcept {
    nowNs += ms * 1'000'000;
    return client.replication.ApplyPending(client.context, nowNs);
}

NetObjectId PlaceRig::IdOf(uint32 label) const noexcept {
    return served_[label - 1].id;
}

PlaceSpot PlaceRig::Local(uint32 label) const noexcept {
    return copies_[label - 1].spot;
}

PlaceSpot PlaceRig::Server(uint32 label) const noexcept {
    return served_[label - 1].spot;
}

bool PlaceRig::IsFinished(uint32 label) const noexcept {
    return copies_[label - 1].finished;
}

bool PlaceRig::IsReleased(uint32 label) const noexcept {
    return copies_[label - 1].released;
}

bool PlaceRig::IsLive(uint32 label) const noexcept {
    const ObjectHandle object = copies_[label - 1].object;
    return !object.IsNull() && client.host.PhaseOf(object, object) != NetObjectPhase::Ending;
}

bool PlaceRig::IsPlaced(uint32 label) const noexcept {
    return IsLive(label) && IsFinished(label) && Local(label) == Server(label);
}

bool PlaceRig::AttachLocally(uint32 label, uint32 parent, int32 value) noexcept {
    return AttachLocallyTo(label, PlaceSpot{.parent = parent, .value = value});
}

bool PlaceRig::AttachLocallyTo(uint32 label, const PlaceSpot& spot) noexcept {
    if (IsAbove(PlaceNode{.label = label}, PlaceNode{.label = spot.parent, .piece = spot.piece})) {
        return false;
    }

    copies_[label - 1].spot = spot;
    return true;
}

void PlaceRig::KillLocally(uint32 label) noexcept {
    Orphan(label);
    client.host.Lose(copies_[label - 1].object);
}

bool PlaceRig::Traced(StringView expected) noexcept {
    const bool same = trace.View() == expected;
    if (!same) {
        Log::Error(LogCategory{"NetTest"}, "Expected {Expected}", expected);
        Log::Error(LogCategory{"NetTest"}, "But got  {Actual}", trace.View());
    }

    trace.Clear();
    return same;
}

uint32 PlaceRig::Count(StringView entry) const noexcept {
    const StringView all = trace.View();
    uint32 count = 0;
    for (usize start = 0; start < all.ByteCount();) {
        usize end = start;
        while (end < all.ByteCount() && all.Data()[end] != ' ') {
            ++end;
        }

        count += StringView(all.Data() + start, end - start) == entry ? 1 : 0;
        start = end + 1;
    }

    return count;
}

uint32 PlaceRig::LabelOf(NetObjectId id) const noexcept {
    // 번호는 돌려 쓴다. 뒤의 것이 지금 것이다.
    for (usize index = served_.Size(); index > 0; --index) {
        if (served_[index - 1].id == id) {
            return static_cast<uint32>(index);
        }
    }

    CHECK(false);
    return 1;
}

uint32 PlaceRig::LabelOf(ObjectHandle object) const noexcept {
    for (usize index = 0; !object.IsNull() && index < copies_.Size(); ++index) {
        if (copies_[index].object == object) {
            return static_cast<uint32>(index + 1);
        }
    }

    return 0;
}

PlaceRig::Received PlaceRig::ReceivedOf(uint32 label) noexcept {
    Received received;
    const Refs* refs = client.Get<Refs>(IdOf(label), 1);
    CHECK(refs != nullptr);
    if (refs == nullptr) {
        return received;
    }

    received.spot.value = refs->spot.count / ValueScale;
    if (copies_[label - 1].final) {
        received.spot.value += FinalOffset;
        return received;
    }

    received.attached = (refs->spot.count & Attached) != 0;
    received.needsPart =
        refs->spot.parents.Size() > 1 && !client.replication.IsPlacementPartLost(IdOf(label));
    received.part = received.needsPart ? refs->spot.parents[1].Handle() : ObjectHandle{};
    received.spot.parent = received.attached ? LabelOf(refs->spot.parents[0].Handle()) : 0;
    received.spot.piece = PieceOf(received.part);
    return received;
}

const PlaceSpot& PlaceRig::SpotOf(PlaceNode node) const noexcept {
    return node.piece != 0 ? pieceCopies_[node.piece - 1].spot : copies_[node.label - 1].spot;
}

PlaceNode PlaceRig::Above(PlaceNode node) const noexcept {
    const PlaceSpot& spot = SpotOf(node);
    return PlaceNode{.label = spot.parent, .piece = spot.parent != 0 ? spot.piece : 0};
}

bool PlaceRig::IsAbove(PlaceNode node, PlaceNode at) const noexcept {
    for (; at.label != 0; at = Above(at)) {
        if (at == node) {
            return true;
        }
    }

    return false;
}

NetPlacementAnswer PlaceRig::Ask(PlaceNode node, const Received& received, usize part) noexcept {
    const uint32 parent = received.spot.parent;
    const NetPlacementAnswer free{.part = static_cast<uint32>(part)};
    if (!received.attached) {
        return free;
    }

    NetPlacementAnswer missing{.state = NetPlacementState::Missing,
                               .blocker = parent != 0 ? IdOf(parent) : NetObjectId{},
                               .part = static_cast<uint32>(part)};
    const bool ready = parent != 0 && IsFinished(parent) && IsLive(parent);
    if (parent != 0 && received.needsPart && (!ready || !IsJoinable(received.part))) {
        const uint32 above = PartIndexOf(parent, received.part);
        missing.blockerPart = above != 0 ? above : NetPlacementAnswer::UnknownPart;
        return missing;
    }

    if (!ready) {
        return missing;
    }

    const PlaceNode target{.label = parent, .piece = received.spot.piece};
    if (IsAbove(node, target)) {
        NetObjectId blocker;
        for (PlaceNode at = target; !(at == node); at = Above(at)) {
            if (IsReleased(at.label)) {
                return free; // 값이 다시 오지 않는다. 옮기며 뗀다
            }

            const PlaceSpot wanted = ReceivedOf(at).spot;
            if (blocker.IsNull() &&
                (wanted.parent != SpotOf(at).parent || wanted.piece != SpotOf(at).piece)) {
                blocker = IdOf(at.label);
            }
        }

        return NetPlacementAnswer{.state = NetPlacementState::Cycle, .blocker = blocker};
    }

    NetPlacementAnswer answer = free;
    for (PlaceNode at = target; at.label != 0; at = Above(at)) {
        const NetObjectId id = IdOf(at.label);
        if (node.piece == 0 && at.piece == 0 && client.replication.IsPlacePending(id)) {
            return NetPlacementAnswer{.state = NetPlacementState::Behind, .blocker = id};
        }

        if (answer.placeFirst.IsNull() && client.replication.WantsPartPlaces(id)) {
            answer.placeFirst = id;
        }

        const usize place = at.piece != 0 ? PlacePartOf(at.piece) : 0;
        if (answer.partsAbove.IsNull() && place != 0 && client.replication.AwaitsPartPlaces(id) &&
            client.replication.IsPartPlacePending(id, place)) {
            answer.partsAbove = id;
        }
    }

    return answer;
}

NetPlacementAnswer PlaceRig::PlacementOf(NetObjectId id) noexcept {
    ++asked;
    const uint32 label = LabelOf(id);
    return Ask(PlaceNode{.label = label}, ReceivedOf(label), 0);
}

bool PlaceRig::OpenReleased(PlaceNode node, const PlaceSpot& spot) noexcept {
    const PlaceNode target{.label = spot.parent, .piece = spot.piece};
    if (!IsAbove(node, target)) {
        return true;
    }

    PlaceNode foreign = target;
    while (!(foreign == node) && !IsReleased(foreign.label)) {
        foreign = Above(foreign);
    }

    if (foreign == node) {
        return false;
    }

    PlaceSpot& loose =
        foreign.piece != 0 ? pieceCopies_[foreign.piece - 1].spot : copies_[foreign.label - 1].spot;
    loose.parent = 0;
    loose.piece = 0;
    return true;
}

bool PlaceRig::Place(NetObjectId id) noexcept {
    const uint32 label = LabelOf(id);
    if (placeFails) {
        Note("fail", label);
        return false;
    }

    const PlaceSpot spot = ReceivedOf(label).spot;
    if (!OpenReleased(PlaceNode{.label = label}, spot)) {
        Note("fail", label); // 통지를 받은 코드가 붙였다
        return false;
    }

    copies_[label - 1].spot = spot;
    CHECK((spot.parent == 0 || (IsFinished(spot.parent) && IsLive(spot.parent))));
    CHECK((spot.piece == 0 || (IsPieceStarted(spot.piece) && IsPieceLive(spot.piece))));
    Note("place", label);
    return true;
}

bool PlaceRig::Hold(NetObjectId id) noexcept {
    const uint32 label = LabelOf(id);
    PlaceSpot& spot = copies_[label - 1].spot;
    const PlaceSpot wanted = ReceivedOf(label).spot;
    if (spot.parent == 0 || (spot.parent == wanted.parent && spot.piece == wanted.piece)) {
        return false;
    }

    spot.parent = 0;
    spot.piece = 0;
    Note("hold", label);
    return true;
}

bool PlaceRig::UseFinalPlace(NetObjectId id) noexcept {
    const uint32 label = LabelOf(id);
    CHECK(!copies_[label - 1].final);
    const Refs* refs = client.Get<Refs>(id, 1);
    if (refs == nullptr || (refs->spot.count & WithFinal) == 0) {
        return false;
    }

    copies_[label - 1].final = true;
    Note("final", label);
    return true;
}

void PlaceRig::OnHost(void* user, HostCall call, NetObjectId id) noexcept {
    auto& rig = *static_cast<PlaceRig*>(user);
    const uint32 label = rig.LabelOf(id);
    Copy& copy = rig.copies_[label - 1];
    switch (call) {
    case HostCall::Spawn:
        copy = Copy{.object = rig.client.host.lastMade};
        break;
    case HostCall::Finish:
        CHECK(!copy.finished);
        copy.finished = true;
        rig.Note("finish", label);
        break;
    case HostCall::Destroy:
        rig.Orphan(label);
        rig.Note("destroy", label);
        break;
    case HostCall::Detach:
        CHECK((copy.finished && !copy.released));
        copy.released = true;
        rig.Note("detach", label);
        break;
    case HostCall::SpawnSubobject:
        (void)rig.onEvent.ExecuteIfBound(PlaceEvent{.name = "made", .label = label});
        break;
    case HostCall::FinishSubobject:
        if (const uint32 piece = rig.PieceOf(rig.client.host.lastFinished); piece != 0) {
            CHECK(!rig.IsPieceStarted(piece));
            rig.pieceCopies_[piece - 1].started = true;
            rig.Note("start", piece);
        }

        break;
    case HostCall::DestroySubobject:
        for (usize index = 0; index < rig.pieceCopies_.Size(); ++index) {
            if (rig.pieceCopies_[index].object == rig.client.host.lastDropped) {
                rig.OrphanPiece(static_cast<uint32>(index + 1));
                rig.Note("gone", static_cast<uint32>(index + 1));
            }
        }

        break;
    default:
        break;
    }
}

// parent의 조각에 붙은 것도 떨어진다.
void PlaceRig::Orphan(uint32 parent) noexcept {
    const auto orphan = [parent](PlaceSpot& spot) noexcept {
        if (spot.parent == parent) {
            spot.parent = 0;
            spot.piece = 0;
        }
    };
    for (Copy& copy : copies_) {
        orphan(copy.spot);
    }

    for (PieceCopy& copy : pieceCopies_) {
        orphan(copy.spot);
    }
}

void PlaceRig::Note(StringView name, uint32 label) noexcept {
    char digits[10];
    usize first = sizeof(digits);
    for (uint32 rest = label; rest != 0 || first == sizeof(digits); rest /= 10) {
        digits[--first] = static_cast<char>('0' + rest % 10);
    }

    CHECK(trace.TryAppend(name));
    CHECK(trace.TryAppend(":"));
    CHECK(trace.TryAppend(StringView(digits + first, sizeof(digits) - first)));
    CHECK(trace.TryAppend(" "));
    (void)onEvent.ExecuteIfBound(PlaceEvent{.name = name, .label = label});
}

} // namespace rocks::net::test
