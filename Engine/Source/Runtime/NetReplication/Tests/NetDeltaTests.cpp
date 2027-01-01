#include "NetReplicationTestSupport.h"

#include "../Private/NetStateWire.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetMemory.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <NetReplication/NetStateCapture.h>
#include <TestSupport/NFailAllocator.h>

// 바뀌지 않은 멤버를 뺀 갱신이다(Docs/Design/GameNetworking 7.72·7.73절).
namespace rocks::net::test {
namespace net_delta_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

// ReplicatedPose의 단위다. 멤버는 선언한 차례가 아니라 안정 ID의 차례로 놓인다. 작은 것은 mode와
// crouched다.
constexpr uint64 Label = 1;
constexpr uint64 Facing = 2;
constexpr uint64 Small = 4;
constexpr uint64 Location = 8;
constexpr uint64 Whole = 15;

usize FieldNamed(const NetSchema& schema, StringView name) noexcept {
    for (usize index = 0; index < schema.Fields().Size(); ++index) {
        if (schema.Fields()[index].name == name) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

Quatd Turned(double radians) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), radians);
}

// 보내는 상태와 받는 상태 하나씩이다.
struct PoseRig {
    PoseRig() noexcept
        : type(types.table.At(types.table.Find(TypeIdOf<ReplicatedMover>()))), pose(allocator),
          received(allocator) {
        field = FieldNamed(Schema(), "pose");
        REQUIRE(Schema().StateSize() <= sizeof(server_));
        Schema().InitializeState(Server());
        Schema().InitializeState(Client());
    }

    ~PoseRig() {
        Schema().ReleaseState(Server());
        Schema().ReleaseState(Client());
    }

    PoseRig(const PoseRig&) = delete;
    PoseRig& operator=(const PoseRig&) = delete;

    const NetSchema& Schema() const noexcept {
        return type->Schema();
    }

    Span<uint8> Server() noexcept {
        return Span<uint8>(server_, sizeof(server_));
    }

    Span<uint8> Client() noexcept {
        return Span<uint8>(client_, sizeof(client_));
    }

    // 바뀐 단위다. 그대로면 0이다.
    uint64 Quantize() noexcept {
        uint64 units = 0;
        const auto changed = Schema().Quantize(field, &pose, Server(), context, &units);
        CHECK(changed);
        return changed && changed.Value() ? units : 0;
    }

    // units를 wire에 쓰고 bit 수를 돌려준다.
    usize Write(uint64 units) noexcept {
        NetBitWriter writer{Span<uint8>(wire)};
        Schema().WriteUpdate(field, Server(), units, 1, writer, NetAudience::Observer, context);
        CHECK(!writer.HasOverflowed());
        return writer.BitPosition();
    }

    Result<bool> Read(usize bits, bool isFirst = false) noexcept {
        NetBitReader reader{Span<const uint8>(wire, (bits + 7) / 8)};
        auto read =
            Schema().ReadUpdate(field, reader, Client(), NetAudience::Observer, context, isFirst);
        CHECK((read ? reader.BitPosition() == bits : reader.HasFailed()));
        return read;
    }

    bool IsSame() noexcept {
        return Schema().IsSame(field, Server(), Client());
    }

    ReplicationTypes types;
    SystemAllocator allocator;
    SharedPtr<const NetTypeSchema> type;
    usize field = 0;
    ReplicatedPose pose;
    ReplicatedPose received;
    NetValueContext context{};
    uint8 wire[512] = {};

private:
    alignas(NetStateAlignment) uint8 server_[256] = {};
    alignas(NetStateAlignment) uint8 client_[256] = {};
};

TEST(NetDelta_ChangedUnitsAreFound) {
    PoseRig rig;
    const NetSchemaField& field = rig.Schema().Fields()[rig.field];
    CHECK((field.unitCount == 4 && field.Units() == Whole && rig.Schema().UnitCount() == 6));
    // 문자열이 든 값은 worker가 할 수 없다.
    CHECK(field.plainDelta == NetSchemaField::NoPlainDelta);
    CHECK(rig.Quantize() == 0);
    rig.pose.location.x = 5.0;
    CHECK(rig.Quantize() == Location);
    rig.pose.crouched = true;
    rig.pose.facing = Turned(1.0);
    CHECK(rig.Quantize() == (Small | Facing));
    REQUIRE(rig.pose.label.TryAssign("scout"));
    rig.pose.mode = 3;
    CHECK(rig.Quantize() == (Small | Label));
    // 단위보다 작게 움직이면 바뀐 것이 아니다.
    rig.pose.location.x = 5.01;
    CHECK(rig.Quantize() == 0);
}

// 작은 멤버는 한 단위이고, 상한을 넘은 것은 마지막 단위에 든다. 가를 것이 없으면 지정자가 없는 것과
// 같다.
TEST(NetDelta_MembersAreGrouped) {
    const FieldNetMeta delta{.delta = true};
    const auto unitsOf = [&](Span<const NetValueShape> members, uint8* units) noexcept {
        const NetValueShape shape{.id = {1, 0},
                                  .name = "value",
                                  .kind = ValueKind::Struct,
                                  .net = &delta,
                                  .children = members};
        NetSchemaFailure failure;
        const auto made = NetSchema::TryMake(
            {.name = "Rig", .fields = Span<const NetValueShape>(&shape, 1)}, &failure);
        CHECK(made);
        if (!made) {
            return uint32{0};
        }

        const NetSchema& schema = *made.Value();
        for (usize index = 0; index < members.Size(); ++index) {
            units[index] = schema.Nodes()[schema.FieldNode(0).firstChild + index].unit;
        }

        CHECK(schema.UnitCount() == schema.Fields()[0].unitCount);
        return uint32{schema.Fields()[0].unitCount};
    };
    const auto address = [](void* value) noexcept { return value; };
    const FieldNetMeta sixteen{.hasRange = true, .integerSpan = 65'535};
    const FieldNetMeta seventeen{.hasRange = true, .integerSpan = 65'536};
    NetValueShape members[70];
    for (usize index = 0; index < 70; ++index) {
        members[index] = {.id = {2, index + 1},
                          .name = "member",
                          .kind = ValueKind::UInt32,
                          .net = &seventeen,
                          .address = address};
    }

    uint8 units[70] = {};
    members[1].net = &sixteen;
    members[3].net = &sixteen;
    CHECK(unitsOf(Span<const NetValueShape>(members, 5), units) == 4);
    CHECK((units[0] == 0 && units[1] == 1 && units[2] == 2 && units[3] == 1 && units[4] == 3));

    members[1].net = &seventeen;
    members[3].net = &seventeen;
    CHECK(unitsOf(Span<const NetValueShape>(members, 64), units) == 64);
    CHECK((units[62] == 62 && units[63] == 63));
    members[69].net = &sixteen;
    CHECK(unitsOf(members, units) == 64);
    CHECK((units[62] == 62 && units[63] == 63 && units[64] == 63 && units[69] == 63));

    CHECK(unitsOf(Span<const NetValueShape>(members, 1), units) == 0);
    members[0].net = &sixteen;
    members[1].net = &sixteen;
    CHECK(unitsOf(Span<const NetValueShape>(members, 2), units) == 0);
}

TEST(NetDelta_MisplacedSpecifiersAreRejected) {
    const auto address = [](void* value) noexcept { return value; };
    const FieldNetMeta delta{.delta = true};
    const FieldNetMeta both{.split = true, .delta = true};
    const NetValueShape members[] = {
        {.id = {2, 1}, .name = "a", .kind = ValueKind::UInt64, .address = address},
        {.id = {2, 2}, .name = "b", .kind = ValueKind::UInt64, .address = address}};
    const NetValueShape inner[] = {{.id = {2, 3},
                                    .name = "c",
                                    .kind = ValueKind::Struct,
                                    .net = &delta,
                                    .address = address,
                                    .children = members}};
    const auto isRejected = [](const NetValueShape& shape) noexcept {
        NetSchemaFailure failure;
        const auto made = NetSchema::TryMake(
            {.name = "Rig", .fields = Span<const NetValueShape>(&shape, 1)}, &failure);
        return !made && made.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(isRejected({.id = {1, 0}, .name = "x", .kind = ValueKind::UInt64, .net = &delta}));
    CHECK(isRejected({.id = {1, 0},
                      .name = "x",
                      .kind = ValueKind::Struct,
                      .math = NetMathType::Vec3,
                      .net = &delta}));
    CHECK(isRejected(
        {.id = {1, 0}, .name = "x", .kind = ValueKind::Struct, .net = &both, .children = members}));
    // 멤버에 지정자를 넘겨 다른 까닭으로 거절되는 것이 아니다.
    NetSchemaFailure failure;
    const NetValueShape split{
        .id = {1, 0}, .name = "x", .kind = ValueKind::Struct, .net = &both, .children = members};
    CHECK(!NetSchema::TryMake({.name = "Rig", .fields = Span<const NetValueShape>(&split, 1)},
                              &failure));
    CHECK(failure.reason == StringView("NetDelta cannot be combined with NetSplit"));
    // 멤버에는 달 수 없다.
    CHECK(isRejected({.id = {1, 0}, .name = "x", .kind = ValueKind::Struct, .children = inner}));
}

// 형식이 다르므로 해시도 다르다.
TEST(NetDelta_SpecifierIsInTheHash) {
    const auto address = [](void* value) noexcept { return value; };
    const FieldNetMeta delta{.delta = true};
    const NetValueShape members[] = {
        {.id = {2, 1}, .name = "a", .kind = ValueKind::UInt64, .address = address},
        {.id = {2, 2}, .name = "b", .kind = ValueKind::UInt64, .address = address}};
    NetValueShape shape{.id = {1, 0}, .name = "x", .kind = ValueKind::Struct, .children = members};
    const auto hashOf = [&shape]() noexcept {
        const auto made =
            NetSchema::TryMake({.name = "Rig", .fields = Span<const NetValueShape>(&shape, 1)});
        CHECK(made);
        return made ? made.Value()->Hash() : ContentHash{};
    };
    const ContentHash plain = hashOf();
    shape.net = &delta;
    CHECK(!(hashOf() == plain));
}

// 실리지 않은 멤버는 받는 쪽의 값이 남는다.
TEST(NetDelta_OnlyWrittenUnitsChange) {
    PoseRig rig;
    rig.pose.location = Vec3d(1.0, 2.0, 3.0);
    rig.pose.facing = Turned(0.5);
    REQUIRE(rig.pose.label.TryAssign("one"));
    CHECK(rig.Quantize() != 0);
    const usize whole = rig.Write(Whole);
    CHECK((rig.Read(whole, true).Value() && rig.IsSame()));
    CHECK(!rig.Read(whole).Value()); // 같은 값이다

    rig.pose.location.x = 9.0;
    rig.pose.mode = 2;
    REQUIRE(rig.pose.label.TryAssign("two"));
    CHECK(rig.Quantize() == (Small | Location | Label));
    const usize part = rig.Write(Location);
    CHECK(part < whole);
    CHECK(rig.Read(part).Value());
    REQUIRE(rig.Schema().Dequantize(rig.field, rig.Client(), &rig.received, rig.context));
    CHECK((rig.received.location.x > 8.9 && rig.received.mode == 0 &&
           rig.received.label.View() == StringView("one")));
    CHECK(rig.Read(rig.Write(Label)).Value());
    CHECK(!rig.IsSame());
    CHECK((rig.Read(rig.Write(Small)).Value() && rig.IsSame()));
}

// 틀린 mask와 잘린 값은 상태를 바꾸지 않는다.
TEST(NetDelta_BadUpdatesLeaveTheState) {
    PoseRig rig;
    rig.pose.location.x = 4.0;
    REQUIRE(rig.pose.label.TryAssign("same"));
    CHECK(rig.Quantize() != 0);
    CHECK(rig.Read(rig.Write(Whole), true).Value());

    // 처음 받는 필드면 모두 실려야 한다.
    CHECK(rig.Read(rig.Write(Location | Facing | Label), true).Error() == ErrorCode::CorruptData);
    NetBitWriter empty{Span<uint8>(rig.wire)};
    WriteFieldMask(empty, NetFieldMask{}, 4);
    CHECK(rig.Read(empty.BitPosition()).Error() == ErrorCode::CorruptData);

    rig.pose.location.x = 7.0;
    REQUIRE(rig.pose.label.TryAssign("another"));
    CHECK(rig.Quantize() == (Location | Label));
    const usize bytes = (rig.Write(Location | Label) + 7) / 8;
    alignas(NetStateAlignment) uint8 before[256];
    platform::MemoryCopy(before, rig.Client().Data(), sizeof(before));
    for (usize size = 0; size < bytes; ++size) {
        NetBitReader reader{Span<const uint8>(rig.wire, size)};
        CHECK(rig.Schema()
                  .ReadUpdate(rig.field, reader, rig.Client(), NetAudience::Observer, rig.context,
                              false)
                  .Error() == ErrorCode::CorruptData);
        CHECK(platform::MemoryEquals(before, rig.Client().Data(), sizeof(before)));
    }
}

// 블록을 갖는 멤버를 읽다가 메모리가 모자라도 앞서 읽은 멤버만 바뀐 값이 되지 않는다. 만든 schema가
// allocator를 쥐므로 시험의 것으로 만든다.
TEST(NetDelta_FailedAllocationLeavesTheState) {
    SystemAllocator system;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    PoseRig rig;
    rig.pose.location.x = 4.0;
    REQUIRE(rig.pose.label.TryAssign("same"));
    CHECK(rig.Quantize() != 0);
    CHECK(rig.Read(rig.Write(Whole), true).Value());
    rig.pose.location.x = 7.0;
    REQUIRE(rig.pose.label.TryAssign("another"));
    CHECK(rig.Quantize() == (Location | Label));
    const usize bits = rig.Write(Location | Label);
    alignas(NetStateAlignment) uint8 before[256];
    platform::MemoryCopy(before, rig.Client().Data(), sizeof(before));
    failing.FailOnAttempt(1);
    CHECK(rig.Read(bits).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(platform::MemoryEquals(before, rig.Client().Data(), sizeof(before)));
    CHECK((rig.Read(bits).Value() && rig.IsSame()));
}

// 보내는 저장소만 단위의 순번을 둔다.
TEST(NetDelta_StoreKeepsUnitRevisions) {
    ReplicationTypes types;
    const auto& type = types.table.At(types.table.Find(TypeIdOf<ReplicatedMover>()));
    const usize pose = FieldNamed(type->Schema(), "pose");
    const usize turns = FieldNamed(type->Schema(), "turns");
    NetStateStore store;
    auto added = store.Add(type, ObjectHandle{.registry = 1, .slot = 1, .generation = 1});
    REQUIRE(added);
    const NetStateRef ref = added.Value();
    const auto holds = [&](uint32 small, uint32 location, uint32 facing, uint32 label) noexcept {
        const Span<const uint32> units = store.UnitRevisions(ref, pose);
        return units.Size() == 4 && units[2] == small && units[3] == location &&
               units[1] == facing && units[0] == label;
    };
    CHECK((holds(0, 0, 0, 0) && store.UnitRevisions(ref, turns).IsEmpty()));
    // 쿠킹된 값 그대로였으면 상대가 아는 것이 없다.
    store.SetUnitRevisions(ref, pose, Location, 3);
    CHECK((holds(3, 3, 3, 3) && store.FieldRevisions(ref)[pose] == 3));
    store.SetUnitRevisions(ref, pose, Location | Label, 5);
    CHECK((holds(3, 5, 3, 5) && store.FieldRevisions(ref)[pose] == 5));
    store.SetFieldRevision(ref, turns, 6);
    CHECK(holds(3, 5, 3, 5));
    // 필드마다 제자리가 있다.
    const usize step = FieldNamed(type->Schema(), "step");
    store.SetUnitRevisions(ref, step, NetAllUnits, 6);
    CHECK((holds(3, 5, 3, 5) && store.UnitRevisions(ref, step).Size() == 2));
    CHECK((store.UnitRevisions(ref, step)[0] == 6 && store.UnitRevisions(ref, step)[1] == 6));
    store.SetFieldRevision(ref, pose, 7);
    CHECK((holds(7, 7, 7, 7) && store.Revision(ref) == 7));

    store.Remove(ref);
    auto again = store.Add(type, ObjectHandle{.registry = 1, .slot = 1, .generation = 1});
    REQUIRE(again);
    CHECK((again.Value() == ref && holds(0, 0, 0, 0)));

    NetStateStore receiving(NetStoreSide::Receiving);
    auto received = receiving.Add(type, ObjectHandle{.registry = 1, .slot = 1, .generation = 1});
    REQUIRE(received);
    receiving.SetFieldRevision(received.Value(), pose, 2);
    CHECK((receiving.UnitRevisions(received.Value(), pose).IsEmpty() &&
           receiving.FieldRevisions(received.Value())[pose] == 2));
    CHECK(receiving.MemoryBytes() < store.MemoryBytes());
}

// 권한 쪽과 받는 쪽, 그 사이의 객체 하나다.
struct MoverRig {
    explicit MoverRig(const NetServerReplicationDesc& desc = {.checksumInterval = 1}) noexcept
        : server(types, desc), client(types, {.recordGuards = desc.recordGuards,
                                              .checksum = desc.checksumInterval != 0}),
          root(server.Make<ReplicatedMover>()) {
        auto added = server.replication.AddConnection(0);
        REQUIRE(added);
        connection = added.Value();
        ReplicatedPose& pose = Mover().pose;
        pose.location = Vec3d(100.0, 200.0, 0.0);
        REQUIRE(pose.label.TryAssign("mover"));
        auto registered = server.replication.Register({.root = root.Handle()}, server.context);
        REQUIRE(registered);
        id = registered.Value();
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        REQUIRE(client.Get<ReplicatedMover>(id) != nullptr);
    }

    ReplicatedMover& Mover() noexcept {
        return server.Get(root);
    }

    // 값을 바꾼 뒤 한 패스를 돈다.
    void Pass() noexcept {
        server.Mark(root.Handle(), "pose");
        server.Pass();
    }

    void Send(TestPacket& packet) noexcept {
        WritePacket(server, connection, packet);
        REQUIRE(packet.bytes != 0);
    }

    bool HasSameState() noexcept {
        return HasConverged(server, client, connection, Span<const NetObjectId>(&id, 1));
    }

    uint64 Partial() const noexcept {
        return server.stats.Total(StatDeltaPartial);
    }

    uint64 Full() const noexcept {
        return server.stats.Total(StatDeltaWhole);
    }

    uint64 Skipped() const noexcept {
        return server.stats.Total(StatDeltaUnitsSkipped);
    }

    ReplicationTypes types;
    ServerSide server;
    ClientSide client;
    RootRef<ReplicatedMover> root;
    uint32 connection = 0;
    NetObjectId id{};
};

TEST(NetDelta_UpdatesCarryOnlyChangedMembers) {
    MoverRig rig;
    CHECK((rig.Partial() == 0 && rig.Full() == 0)); // 만들기에는 단위가 없다
    rig.Mover().pose.location.x = 150.0;
    rig.Pass();
    CHECK(Deliver(rig.server, rig.client, rig.connection) == 1);
    CHECK((rig.Partial() == 1 && rig.Skipped() == 3 && rig.HasSameState()));

    // 두 패스에 나뉘어 바뀌었어도 확정되지 않은 것은 모두 간다.
    rig.Mover().pose.facing = Turned(1.0);
    rig.Pass();
    rig.Mover().pose.mode = 2;
    rig.Pass();
    CHECK(Deliver(rig.server, rig.client, rig.connection) == 1);
    CHECK((rig.Partial() == 2 && rig.Skipped() == 5 && rig.HasSameState()));

    // 바꿨다가 되돌린 멤버도 간다. 그사이의 값을 받았을 수 있다.
    rig.Mover().pose.location.x = 160.0;
    rig.Pass();
    rig.Mover().pose.location.x = 150.0;
    rig.Pass();
    CHECK(Deliver(rig.server, rig.client, rig.connection) == 1);
    CHECK((rig.Partial() == 3 && rig.Skipped() == 8 && rig.HasSameState()));
}

// 회전이 실린 레코드를 잃고 위치의 레코드만 오면, 그 레코드에 회전도 있어야 한다.
TEST(NetDelta_LostMembersComeWithTheNextRecord) {
    MoverRig rig;
    TestPacket packets[2];
    rig.Mover().pose.facing = Turned(1.0);
    rig.Pass();
    rig.Send(packets[0]);
    rig.Mover().pose.location.x = 300.0;
    rig.Pass();
    rig.Send(packets[1]);
    CHECK(rig.Skipped() == 3 + 2);
    CHECK(ReadPacket(rig.client, packets[1].Body()) == ErrorCode::None);
    CHECK(rig.HasSameState());
    Resolve(rig.server, rig.connection, packets[0], false);
    Resolve(rig.server, rig.connection, packets[1], true);
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK((rig.HasSameState() && rig.server.replication.IsSettled(rig.connection)));

    // 모두 확정된 뒤에는 다시 바뀐 것만이다.
    const uint64 skipped = rig.Skipped();
    rig.Mover().pose.location.x = 301.0;
    rig.Pass();
    CHECK(Deliver(rig.server, rig.client, rig.connection) == 1);
    CHECK((rig.Skipped() == skipped + 3 && rig.HasSameState()));
}

// 꺼도 순번은 이어 적으므로 다시 켜면 맞는다.
TEST(NetDelta_CanBeSwitchedWhileRunning) {
    MoverRig rig;
    rig.server.replication.SetSendSettings({.leavesOutKnownMembers = false});
    rig.Mover().pose.location.x = 1.0;
    rig.Pass();
    CHECK(Deliver(rig.server, rig.client, rig.connection) == 1);
    CHECK((rig.Full() == 1 && rig.Partial() == 0 && rig.HasSameState()));
    rig.Mover().pose.facing = Turned(2.0);
    rig.Pass();
    rig.server.replication.SetSendSettings({});
    rig.Mover().pose.mode = 5;
    rig.Pass();
    CHECK(Deliver(rig.server, rig.client, rig.connection) == 1);
    CHECK((rig.Partial() == 1 && rig.Skipped() == 2 && rig.HasSameState()));
}

// 닫힌 동안의 변경은 가지 않았는데 확정은 앞으로 갔다. 다시 열면 통째로 간다.
TEST(NetDelta_ReopenedFieldsAreWhole) {
    MoverRig rig({.checksumInterval = 0});
    const Guid pose = rig.server.FieldId(rig.root.Handle(), "pose");
    REQUIRE(rig.server.replication.SetFieldReplicated(rig.root.Handle(), pose, false));
    rig.server.Pass();
    rig.Mover().pose.facing = Turned(1.0);
    rig.Pass();
    rig.Mover().turns = 1;
    rig.server.Mark(rig.root.Handle(), "turns");
    rig.server.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK((rig.Partial() == 0 && rig.Full() == 0));
    REQUIRE(rig.server.replication.SetFieldReplicated(rig.root.Handle(), pose, true));
    rig.server.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK((rig.Partial() == 0 && rig.Full() == 1 && rig.HasSameState()));
}

// 확정되지 않은 더한 부분은 상대가 처음부터 시작할 수 있으므로 통째로 간다.
TEST(NetDelta_UnconfirmedPartsAreWhole) {
    MoverRig rig;
    auto part = rig.server.Make<ReplicatedMover>();
    rig.client.host.otherParts = TypeIdOf<ReplicatedMover>();
    REQUIRE(rig.server.replication.AddSubobject(rig.id, part.Handle(), rig.server.context));
    rig.server.Pass();
    TestPacket packets[2];
    rig.Send(packets[0]);
    CHECK((rig.Full() == 2 && rig.Partial() == 0)); // pose와 step이다
    rig.server.Get(part).pose.location.x = 8.0;
    rig.server.Mark(part.Handle(), "pose");
    rig.server.Pass();
    rig.Send(packets[1]);
    CHECK((rig.Full() == 4 && rig.Partial() == 0));
    CHECK(ReadPacket(rig.client, packets[1].Body()) == ErrorCode::None);
    Resolve(rig.server, rig.connection, packets[0], false);
    Resolve(rig.server, rig.connection, packets[1], true);
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK(rig.HasSameState());
    const uint64 whole = rig.Full();
    rig.server.Get(part).pose.location.x = 9.0;
    rig.server.Mark(part.Handle(), "pose");
    rig.server.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK((rig.Full() == whole && rig.Partial() != 0 && rig.HasSameState()));
}

// 조종하게 된 연결은 처음부터 다시 받는다. 예측하는 쪽의 정밀도로는 아직 받은 것이 없다.
TEST(NetDelta_NewControllersGetWholeValues) {
    MoverRig rig;
    REQUIRE(rig.server.replication.SetController(rig.id, rig.connection));
    rig.Mover().pose.location.x = 5.0;
    rig.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK((rig.Full() != 0 && rig.Partial() == 0 && rig.HasSameState()));
    rig.Mover().pose.location.x = 6.0;
    rig.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK((rig.Partial() == 1 && rig.HasSameState()));
}

// 메시지로 가는 레코드도 확정된 것에서 이어 싣는다.
TEST(NetDelta_LargeRecordsLeaveOutKnownMembers) {
    ReplicationTypes types;
    ServerSide server(types, {.checksumInterval = 1});
    ClientSide client(types, {.checksum = true});
    client.host.firstPart = TypeIdOf<ReplicatedMover>();
    auto added = server.replication.AddConnection(0);
    REQUIRE(added);
    const uint32 connection = added.Value();
    auto root = server.Make<ReplicatedInventory>();
    auto part = server.Make<ReplicatedMover>();
    const NetBasePart parts[] = {{.object = part.Handle()}};
    auto registered =
        server.replication.Register({.root = root.Handle(), .subobjects = parts}, server.context);
    REQUIRE(registered);
    const NetObjectId id = registered.Value();
    server.Pass();
    (void)Deliver(server, client, connection);

    for (int32 value = 0; value < 500; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    server.Get(part).pose.location.x = 30.0;
    server.Mark(part.Handle(), "pose");
    server.Pass();
    TestPacket packet;
    TestMessages messages(types.allocator);
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(packet.bytes == 0);
    REQUIRE(server.replication.SendLargeRecords(connection, messages, server.context) == 1);
    const uint64 skipped = server.stats.Total(StatDeltaUnitsSkipped);
    CHECK(skipped != 0);

    // 메시지가 가는 동안 다른 멤버가 바뀐다.
    server.Get(part).pose.facing = Turned(1.0);
    server.Mark(part.Handle(), "pose");
    server.Pass();
    CHECK(messages.DeliverNext(server, client, connection));
    (void)Deliver(server, client, connection);
    CHECK(server.stats.Total(StatDeltaUnitsSkipped) == skipped + 3);
    CHECK(HasConverged(server, client, connection, Span<const NetObjectId>(&id, 1)));
}

// 보낼 수 없는 값이라 전의 상태가 남는 동안에도, 없어진 대상을 지운 것은 어느 단위에 있든 간다.
TEST(NetDelta_LostTargetsAreSent) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    auto added = server.replication.AddConnection(0);
    REQUIRE(added);
    const uint32 connection = added.Value();
    auto root = server.Make<ReplicatedPlace>();
    auto kept = server.Make<ReplicatedWriter>();
    auto lost = server.Make<ReplicatedWriter>();
    const auto idOf = [&](ObjectHandle object) noexcept {
        auto registered = server.replication.Register({.root = object}, server.context);
        CHECK(registered);
        return registered ? registered.Value() : NetObjectId{};
    };
    const NetObjectId id = idOf(root.Handle());
    const NetObjectId keptId = idOf(kept.Handle());
    const NetObjectId lostId = idOf(lost.Handle());
    ReplicatedSpot& spot = server.Get(root).spot;
    for (const ObjectHandle object : {kept.Handle(), lost.Handle()}) {
        REQUIRE(spot.parents.TryPushBack(WeakObjectRef<Object>(object)));
    }

    server.Mark(root.Handle(), "spot");
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(client.Get<ReplicatedPlace>(id)->spot.parents.Size() == 2);
    REQUIRE(spot.parents.TryPushBack(WeakObjectRef<Object>())); // 상한은 둘이다
    server.Mark(root.Handle(), "spot");
    server.Pass();
    (void)Deliver(server, client, connection);
    server.replication.Unregister(lostId);
    server.Pass();
    const uint64 partial = server.stats.Total(StatDeltaPartial);
    (void)Deliver(server, client, connection);
    const ReplicatedSpot& copy = client.Get<ReplicatedPlace>(id)->spot;
    REQUIRE(copy.parents.Size() == 2);
    CHECK((copy.parents[0].Handle() == client.replication.Find(keptId) &&
           copy.parents[1].Handle().IsNull()));
    // 상태를 지운 것은 어느 멤버인지 가리지 않고 모두 싣는다.
    CHECK(server.stats.Total(StatDeltaPartial) == partial);
}

// 작업으로 나눈 양자화도 같은 단위를 낸다.
TEST(NetDelta_JobsFindTheSameUnits) {
    ReplicationTypes types;
    NetJobWorkers workers(3);
    constexpr uint32 Count = 200;
    struct Side {
        explicit Side(ReplicationTypes& types) noexcept
            : registry(types.allocator, types.types, {0x4e534a43, 1}) {
            REQUIRE(stats.TryInitialize(NetStatScope::Host));
            REQUIRE(capture.TryAttach());
            for (uint32 index = 0; index < Count; ++index) {
                auto created = registry.NewObject<ReplicatedMover>(
                    access, TypeIdOf<ReplicatedMover>(), {}, {});
                REQUIRE(created);
                movers[index] = Move(created.Value());
                auto added = capture.Add(movers[index].Handle(), NetStateOrigin::Spawned, context);
                REQUIRE(added);
                refs[index] = added.Value();
            }
        }

        // 패스마다 객체의 번호로 정한 멤버만 바뀐다.
        void Change(uint32 pass) noexcept {
            for (uint32 index = 0; index < Count; ++index) {
                auto borrow = registry.Resolve<ReplicatedMover>(access, movers[index].Handle());
                REQUIRE(borrow);
                ReplicatedStep& step = borrow.Value().Get().Value()->step;
                step.place.x += (index + pass) % 3 == 0 ? 1.0 : 0.0;
                step.count += (index + pass) % 5 == 0 ? 1 : 0;
                store.MarkAllDirty(refs[index]);
            }
        }

        PlainReferences references;
        ObjectRegistry registry;
        ObjectAccessContext access = registry.OwnerAccess();
        NetSchemaCache schemas;
        NetStateStore store;
        NetStatBlock stats;
        NetValueContext context{.references = &references, .stats = &stats};
        NetStateCapture capture{registry, access, schemas, store};
        RootRef<ReplicatedMover> movers[Count];
        NetStateRef refs[Count];
    };

    auto alone = UniquePtr<Side>::TryMake(types.allocator, types);
    auto shared = UniquePtr<Side>::TryMake(types.allocator, types);
    REQUIRE((alone && shared));
    NetJobRunner jobs;
    jobs.SetWorkers(&workers.scheduler);
    const NetSchema& schema = alone.Value()->store.Type(alone.Value()->refs[0])->Schema();
    const usize step = FieldNamed(schema, "step");
    CHECK((schema.Fields()[step].unitCount == 2 && schema.Fields()[step].plainDelta == 0));
    uint32 partial = 0;
    for (uint32 pass = 1; pass <= 4; ++pass) {
        alone.Value()->Change(pass);
        shared.Value()->Change(pass);
        REQUIRE(alone.Value()->capture.Capture(pass, alone.Value()->context, nullptr));
        auto captured = shared.Value()->capture.Capture(pass, shared.Value()->context, &jobs);
        REQUIRE(captured);
        CHECK(captured.Value().shared >= Count);
        uint32 wrong = 0;
        for (uint32 index = 0; index < Count; ++index) {
            // 처음에는 모두 첫 순번이다. 둘 다 같은 길로 가므로 아는 답과도 견준다.
            uint32 counted = 1;
            uint32 moved = 1;
            for (uint32 past = 2; past <= pass; ++past) {
                moved = (index + past) % 3 == 0 ? past : moved;
                counted = (index + past) % 5 == 0 ? past : counted;
            }

            const Span<const uint32> mine =
                alone.Value()->store.UnitRevisions(alone.Value()->refs[index], step);
            const Span<const uint32> theirs =
                shared.Value()->store.UnitRevisions(shared.Value()->refs[index], step);
            wrong += mine[0] != theirs[0] || mine[1] != theirs[1];
            wrong += mine[0] != counted || mine[1] != moved; // 단위의 차례는 안정 ID의 것이다
            partial += mine[0] != mine[1];
        }

        CHECK(wrong == 0);
    }

    CHECK(partial > Count);
}

// 작업이 나르는 자리는 타입마다 정해져 있다. 넘은 필드는 게임 스레드가 한다.
TEST(NetDelta_PlainFieldsHaveALimit) {
    const auto address = [](void* value) noexcept { return value; };
    const FieldNetMeta delta{.delta = true};
    const NetValueShape members[] = {
        {.id = {2, 1}, .name = "a", .kind = ValueKind::UInt64, .address = address},
        {.id = {2, 2}, .name = "b", .kind = ValueKind::UInt64, .address = address}};
    NetValueShape shapes[NetMaxPlainDeltaFields + 1];
    for (usize index = 0; index <= NetMaxPlainDeltaFields; ++index) {
        shapes[index] = {.id = {1, index + 1},
                         .name = "pair",
                         .kind = ValueKind::Struct,
                         .net = &delta,
                         .children = members};
    }

    const auto made = NetSchema::TryMake({.name = "Rig", .fields = shapes});
    REQUIRE(made);
    const NetSchema& schema = *made.Value();
    CHECK(schema.PlainFields() == (uint64{1} << NetMaxPlainDeltaFields) - 1);
    for (usize index = 0; index < NetMaxPlainDeltaFields; ++index) {
        CHECK(schema.Fields()[index].plainDelta == index);
    }

    CHECK(schema.Fields()[NetMaxPlainDeltaFields].plainDelta == NetSchemaField::NoPlainDelta);
    CHECK(schema.UnitCount() == 2 * (NetMaxPlainDeltaFields + 1));
}

// 지연과 손실에 소유, 조종, 범위, 닫힌 필드가 바뀌는 것이 섞여도 받는 쪽의 값은 언제나 서버가
// 가졌던 값 하나이고, 끝에는 같다.
TEST(NetDelta_ReceivedValuesWereAlwaysReal) {
    struct Value {
        uint8 mode = 0;
        bool crouched = false;
        int32 place = 0;
        int32 turn = 0;

        bool operator==(const Value&) const noexcept = default;
    };
    constexpr uint32 Steps = 600;
    constexpr uint32 Waiting = 6;
    uint32 absent = 0;
    uint32 blank = 0;
    for (uint32 seed = 1; seed <= 8; ++seed) {
        const bool leavesOut = seed % 4 != 0;
        MoverRig rig;
        rig.server.replication.SetSendSettings({.leavesOutKnownMembers = leavesOut});
        RandomStream random(uint64{seed} * 7'919);
        Value now{.place = 10};
        const auto put = [&]() noexcept {
            ReplicatedPose& pose = rig.Mover().pose;
            pose.mode = now.mode;
            pose.crouched = now.crouched;
            pose.location = Vec3d(now.place * 10.0, 200.0, 0.0);
            pose.facing = Turned(now.turn * 0.5);
        };
        const auto got = [&]() noexcept {
            const ReplicatedPose& pose = rig.client.Get<ReplicatedMover>(rig.id)->pose;
            return Value{
                .mode = pose.mode,
                .crouched = pose.crouched,
                .place = static_cast<int32>(pose.location.x / 10.0 + 0.5),
                .turn = static_cast<int32>(4.0 * math::Atan2(pose.facing.z, pose.facing.w) + 0.5)};
        };
        NetServerReplication& server = rig.server.replication;
        const Guid pose = rig.server.FieldId(rig.root.Handle(), "pose");
        bool isOwned = false;
        bool isControlled = false;
        bool isOwnerOnly = false;
        bool isOpen = true;
        bool wasClosed = false;
        const auto apply = [&]() noexcept {
            REQUIRE(server.SetOwner(rig.id, isOwned ? rig.connection : 0));
            REQUIRE(server.SetController(rig.id, isControlled ? rig.connection : 0));
            REQUIRE(server.SetFilter(
                rig.id, isOwnerOnly ? NetObjectFilter::OwnerOnly : NetObjectFilter::Always,
                seed % 2 == 0, Name{}));
            REQUIRE(server.SetFieldReplicated(rig.root.Handle(), pose, isOpen));
        };
        put();
        Array<Value> history(rig.types.allocator);
        REQUIRE(history.TryPushBack(now));
        Array<TestPacket> waiting(rig.types.allocator);
        uint32 lost = 0;
        for (uint32 step = 0; step < Steps; ++step) {
            const uint32 rule = random.NextUInt32Below(60);
            isOwned = isOwned != (rule == 0);
            isControlled = isControlled != (rule == 1);
            isOwnerOnly = isOwnerOnly != (rule == 2);
            isOpen = isOpen != (rule == 3);
            wasClosed = wasClosed || !isOpen;
            if (rule < 4) {
                apply();
            }

            switch (random.NextUInt32Below(6)) {
            case 0:
                now.mode = static_cast<uint8>(random.NextUInt32Below(8));
                break;
            case 1:
                now.crouched = !now.crouched;
                break;
            case 2:
                now.turn = static_cast<int32>(random.NextUInt32Below(6));
                break;
            default:
                now.place = static_cast<int32>(random.NextUInt32Below(1000));
                break;
            }

            put();
            REQUIRE(history.TryPushBack(now));
            rig.Pass();
            TestPacket packet;
            WritePacket(rig.server, rig.connection, packet);
            if (packet.bytes != 0) {
                REQUIRE(waiting.TryPushBack(packet));
            }

            while (waiting.Size() > random.NextUInt32Below(Waiting)) {
                const bool arrives = random.NextUInt32Below(4) != 0;
                lost += arrives ? 0 : 1;
                if (arrives) {
                    REQUIRE(ReadPacket(rig.client, waiting[0].Body()) == ErrorCode::None);
                    const bool isHere = rig.client.Get<ReplicatedMover>(rig.id) != nullptr;
                    absent += isHere ? 0 : 1;
                    const Value value = isHere ? got() : now;
                    // 필드가 닫힌 동안 만든 객체의 값은 처음 값 그대로다. 서버의 y는 0이 아니다.
                    const bool isBlank =
                        isHere && rig.client.Get<ReplicatedMover>(rig.id)->pose.location.y == 0.0;
                    blank += isBlank ? 1 : 0;
                    bool isReal = isBlank && wasClosed && value == Value{};
                    for (const Value& past : history) {
                        isReal = isReal || (!isBlank && past == value);
                    }

                    REQUIRE(isReal);
                }

                Resolve(rig.server, rig.connection, waiting[0], arrives);
                REQUIRE(waiting.TryRemoveAt(0));
            }
        }

        for (const TestPacket& packet : waiting) {
            Resolve(rig.server, rig.connection, packet, false);
        }

        isOwnerOnly = false;
        isOpen = true;
        apply();
        for (uint32 pass = 0; pass < 3; ++pass) {
            rig.server.Pass();
            (void)Deliver(rig.server, rig.client, rig.connection);
        }

        REQUIRE(rig.client.Get<ReplicatedMover>(rig.id) != nullptr);
        CHECK((lost > Steps / 10 && got() == now && rig.HasSameState()));
        CHECK(rig.client.stats.Total(StatReplChecksumMismatch) == 0);
        CHECK((rig.Skipped() != 0) == leavesOut);
    }

    CHECK((absent != 0 && blank != 0));
}

} // namespace net_delta_tests_file
} // namespace rocks::net::test
