#include "NetPlaceTestSupport.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::net::test {

using namespace reflection_fixture;

namespace {

constexpr int32 Attached = 1;
constexpr int32 WithFinal = 2;
constexpr int32 ValueScale = 4;

NetClientReplicationDesc PlacedDesc() noexcept {
    NetClientReplicationDesc desc;
    desc.placementType = TypeIdOf<ReplicatedReferences>();
    return desc;
}

} // namespace

PlaceRig::PlaceRig(ReplicationTypes& types, Allocator* objects,
                   const NetServerReplicationDesc& desc) noexcept
    : server(types, desc), client(types, PlacedDesc(), objects), trace(types.allocator),
      served_(types.allocator), copies_(types.allocator) {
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

uint32 PlaceRig::Add(uint32 parent, int32 value) noexcept {
    Served served;
    served.root = server.Make<Writer>();
    served.place = server.Make<Refs>();
    served.limb = server.Make<Links>();
    CHECK(served_.TryPushBack(rocks::Move(served)));
    CHECK(copies_.TryPushBack(Copy{}));
    const auto label = static_cast<uint32>(served_.Size());
    // 첫 값도 갱신과 같은 길로 적는다.
    Move(label, parent, value);
    Served& made = served_[label - 1];
    const NetBasePart parts[] = {{.object = made.place.Handle()}, {.object = made.limb.Handle()}};
    auto id = server.replication.Register({.root = made.root.Handle(), .subobjects = parts},
                                          server.context);
    CHECK(id);
    made.id = id ? id.Value() : NetObjectId{};
    return label;
}

void PlaceRig::Move(uint32 label, uint32 parent, int32 value, bool onLimb) noexcept {
    Served& served = served_[label - 1];
    served.spot = PlaceSpot{.parent = parent, .value = value};
    served.onLimb = onLimb;
    Publish(label);
}

void PlaceRig::Publish(uint32 label) noexcept {
    Served& served = served_[label - 1];
    Refs& refs = server.Get(served.place);
    const uint32 parent = served.spot.parent;
    refs.target =
        WeakObjectRef<Object>(parent != 0 ? served_[parent - 1].root.Handle() : ObjectHandle{});
    refs.members.Clear();
    if (served.onLimb) {
        CHECK(refs.members.TryPushBack(WeakObjectRef<Object>(served_[parent - 1].limb.Handle())));
    }

    refs.count = served.spot.value * ValueScale + (parent != 0 ? Attached : 0) +
                 (served.withFinal ? WithFinal : 0);
    server.Mark(served.place.Handle(), "target");
    server.Mark(served.place.Handle(), "members");
    server.Mark(served.place.Handle(), "count");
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
    CHECK(!packet.more);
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
    return Read(packet);
}

void PlaceRig::Settle() noexcept {
    for (uint32 round = 0; round < 6; ++round) {
        CHECK(Exchange() == ErrorCode::None);
    }

    CHECK(server.replication.IsSettled(connection));
}

usize PlaceRig::Apply(uint64 ms) noexcept {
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
    if (IsAbove(label, parent)) {
        return false;
    }

    copies_[label - 1].spot = PlaceSpot{.parent = parent, .value = value};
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

bool PlaceRig::IsAbove(uint32 label, uint32 at) const noexcept {
    for (; at != 0; at = copies_[at - 1].spot.parent) {
        if (at == label) {
            return true;
        }
    }

    return false;
}

PlaceRig::Received PlaceRig::ReceivedOf(uint32 label) noexcept {
    Received received;
    const Refs* refs = client.Get<Refs>(IdOf(label), 1);
    CHECK(refs != nullptr);
    if (refs == nullptr) {
        return received;
    }

    received.spot.value = refs->count / ValueScale;
    if (copies_[label - 1].final) {
        received.spot.value += FinalOffset;
        return received;
    }

    received.attached = (refs->count & Attached) != 0;
    received.needsLimb = !refs->members.IsEmpty();
    received.hasLimb = received.needsLimb && !refs->members[0].Handle().IsNull();
    received.spot.parent = received.attached ? LabelOf(refs->target.Handle()) : 0;
    return received;
}

NetPlacementAnswer PlaceRig::PlacementOf(NetObjectId id) noexcept {
    ++asked;
    const uint32 label = LabelOf(id);
    const Received received = ReceivedOf(label);
    const uint32 parent = received.spot.parent;
    if (!received.attached) {
        return NetPlacementAnswer{};
    }

    if (parent == 0 || !IsFinished(parent) || !IsLive(parent) ||
        (received.needsLimb && !received.hasLimb && !client.replication.IsPlacementPartLost(id))) {
        return NetPlacementAnswer{.state = NetPlacementState::Missing,
                                  .blocker = parent != 0 ? IdOf(parent) : NetObjectId{}};
    }

    if (IsAbove(label, parent)) {
        NetObjectId blocker;
        for (uint32 at = parent; at != label; at = Local(at).parent) {
            if (IsReleased(at)) {
                return NetPlacementAnswer{}; // 값이 다시 오지 않는다. Place가 뗀다
            }

            if (blocker.IsNull() && ReceivedOf(at).spot.parent != Local(at).parent) {
                blocker = IdOf(at);
            }
        }

        return NetPlacementAnswer{.state = NetPlacementState::Cycle, .blocker = blocker};
    }

    for (uint32 at = parent; at != 0; at = Local(at).parent) {
        if (client.replication.IsPlacePending(IdOf(at))) {
            return NetPlacementAnswer{.state = NetPlacementState::Behind, .blocker = IdOf(at)};
        }
    }

    return NetPlacementAnswer{};
}

bool PlaceRig::Place(NetObjectId id) noexcept {
    const uint32 label = LabelOf(id);
    if (placeFails) {
        Note("fail", label);
        return false;
    }

    const PlaceSpot spot = ReceivedOf(label).spot;
    if (IsAbove(label, spot.parent)) {
        uint32 foreign = spot.parent;
        while (foreign != label && !IsReleased(foreign)) {
            foreign = Local(foreign).parent;
        }

        if (foreign == label) {
            Note("fail", label); // 통지를 받은 코드가 붙였다
            return false;
        }

        copies_[foreign - 1].spot.parent = 0;
    }

    copies_[label - 1].spot = spot;
    CHECK((spot.parent == 0 || (IsFinished(spot.parent) && IsLive(spot.parent))));
    Note("place", label);
    return true;
}

bool PlaceRig::Hold(NetObjectId id) noexcept {
    const uint32 label = LabelOf(id);
    PlaceSpot& spot = copies_[label - 1].spot;
    if (spot.parent == 0 || spot.parent == ReceivedOf(label).spot.parent) {
        return false;
    }

    spot.parent = 0;
    Note("hold", label);
    return true;
}

bool PlaceRig::UseFinalPlace(NetObjectId id) noexcept {
    const uint32 label = LabelOf(id);
    CHECK(!copies_[label - 1].final);
    const Refs* refs = client.Get<Refs>(id, 1);
    if (refs == nullptr || (refs->count & WithFinal) == 0) {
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
    default:
        break;
    }
}

void PlaceRig::Orphan(uint32 parent) noexcept {
    for (Copy& copy : copies_) {
        copy.spot.parent = copy.spot.parent == parent ? 0 : copy.spot.parent;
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
