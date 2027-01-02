#include "../Private/NetTrafficMeter.h"

#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/NFailAllocator.h>

// 무엇이 대역을 쓰는지 재는 규칙의 시험이다(Docs/Design/GameNetworking 6.43절).
namespace rocks::net::test {
namespace net_traffic_meter_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr uint64 Window = NetTrafficMeter::WindowNs;

uint32 SchemaOf(const ReplicationTypes& types, TypeId type) noexcept {
    const uint32 number = types.table.Find(type);
    CHECK(number != NetSchemaTable::NotFound);
    return number;
}

uint32 FieldOf(const NetSchema& schema, StringView name) noexcept {
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (StringView(schema.Fields()[field].name) == name) {
            return static_cast<uint32>(field);
        }
    }

    CHECK(false);
    return 0;
}

bool Has(StringView text, StringView part) noexcept {
    return text.Contains(part, StringComparison::CaseSensitive);
}

StringView FirstLine(StringView text) noexcept {
    const usize end = text.Find("\n");
    return end == StringView::NotFound ? text : text.SliceBytes(0, end);
}

// 누적 수를 갖고 있는 권한 쪽 대신이다.
struct MeterRig {
    explicit MeterRig(ReplicationTypes& types) noexcept
        : table(types.table), writer(SchemaOf(types, TypeIdOf<ReplicatedWriter>())),
          totals(types.allocator) {
        REQUIRE(totals.TryResize(table.Count()));
        REQUIRE(meter.TryInitialize(table.Count()));
    }

    void Advance(uint64 nowNs) noexcept {
        meter.Advance(nowNs, totals.View());
    }

    void AddField(uint32 field, usize bits) noexcept {
        log.AddField({.schema = writer, .field = field, .bits = static_cast<uint32>(bits)});
    }

    // 객체 하나의 레코드다. speed가 0이 아니면 필드 speed와 rank가 들었다.
    void Send(uint32 connection, NetObjectId object, usize bits, bool create = false,
              usize speed = 0, usize rank = 0) noexcept {
        const NetSchema& schema = table.At(writer)->Schema();
        log.SetOn(meter.IsDetailed());
        if (speed != 0) {
            AddField(FieldOf(schema, "speed"), speed);
            AddField(FieldOf(schema, "rank"), rank);
        }

        log.Commit({.connection = connection,
                    .object = object,
                    .schema = writer,
                    .bits = bits,
                    .create = create},
                   log.FieldCount());
        meter.Take(log);
        ++totals[writer].records;
        totals[writer].creates += create ? 1 : 0;
        totals[writer].bits += bits;
    }

    StringView Describe(NetTrafficView view, uint32 connection = 0) noexcept {
        text.Clear();
        CHECK(meter.Describe(view, connection, table, text));
        return text.View();
    }

    const NetSchemaTable& table;
    uint32 writer = 0;
    Array<NetSchemaTraffic> totals;
    NetTrafficMeter meter;
    NetTrafficLog log;
    SystemAllocator system;
    StringBuilder<1024> text{system};
};

TEST(NetTraffic_GroupsBitsBySchemaObjectAndField) {
    ReplicationTypes types;
    MeterRig rig(types);
    const NetObjectId object(5, 2);
    rig.meter.SetDetailed(true);
    rig.Advance(100);
    CHECK(rig.meter.IsDetailed());
    rig.Send(1, object, 1000, true, 300, 200);
    rig.Send(2, object, 500);
    rig.totals[rig.writer].resent = 1;
    rig.Advance(100 + Window);
    CHECK(
        rig.Describe(NetTrafficView::Schemas) ==
        StringView("1.5 kbps of records over 1.00 s\n"
                   "     kbps  share  records/s  bits/record  creates/s  resent/s  large/s  class\n"
                   "      1.5 100.0%        2.0        750.0        1.0       1.0      0.0  "
                   "ReplicatedWriter\n"));
    CHECK(
        rig.Describe(NetTrafficView::Objects) ==
        StringView("1.5 kbps of records over 1.00 s\n"
                   "     kbps  share  records/s  bits/record  creates/s  object\n"
                   "      1.5 100.0%        2.0        750.0        1.0  #5.2 ReplicatedWriter\n"));
    CHECK(rig.Describe(NetTrafficView::Fields) ==
          StringView("1.5 kbps of records over 1.00 s\n"
                     "     kbps  share   writes/s   bits/write  field\n"
                     "      1.0  66.7%        2.0        500.0  ReplicatedWriter (record header)\n"
                     "      0.3  20.0%        1.0        300.0  ReplicatedWriter.speed\n"
                     "      0.2  13.3%        1.0        200.0  ReplicatedWriter.rank\n"));

    // 한 연결의 몫이다.
    CHECK(rig.Describe(NetTrafficView::Schemas, 2) ==
          StringView("0.5 kbps of records over 1.00 s\n"
                     "     kbps  share  records/s  bits/record  creates/s  class\n"
                     "      0.5 100.0%        1.0        500.0        0.0  ReplicatedWriter\n"));
    CHECK(rig.Describe(NetTrafficView::Fields, 1) ==
          StringView("1.0 kbps of records over 1.00 s\n"
                     "     kbps  share   writes/s   bits/write  field\n"
                     "      0.5  50.0%        1.0        500.0  ReplicatedWriter (record header)\n"
                     "      0.3  30.0%        1.0        300.0  ReplicatedWriter.speed\n"
                     "      0.2  20.0%        1.0        200.0  ReplicatedWriter.rank\n"));
    CHECK(rig.Describe(NetTrafficView::Objects, 3) ==
          StringView("0.0 kbps of records over 1.00 s\n"
                     "     kbps  share  records/s  bits/record  creates/s  object\n"));
}

// 닫힌 구간만 보이고, 켜고 끄기는 다음 구간부터다.
TEST(NetTraffic_WindowsCloseOncePerSecond) {
    ReplicationTypes types;
    MeterRig rig(types);
    const NetObjectId object(1, 1);
    CHECK(Has(rig.Describe(NetTrafficView::Schemas), "nothing has been measured yet"));
    rig.Advance(0);
    rig.Send(1, object, 400);
    rig.Advance(Window - 1);
    CHECK(Has(rig.Describe(NetTrafficView::Schemas), "nothing has been measured yet"));
    // 패스가 늦으면 구간이 길어지고, 그 길이로 나눈다.
    rig.Advance(2 * Window);
    CHECK(FirstLine(rig.Describe(NetTrafficView::Schemas)) ==
          StringView("0.2 kbps of records over 2.00 s"));
    CHECK(Has(rig.Describe(NetTrafficView::Objects), "net.stats.fields"));
    CHECK(Has(rig.Describe(NetTrafficView::Schemas, 1), "net.stats.fields"));

    rig.meter.SetDetailed(true);
    CHECK(!rig.meter.IsDetailed());
    CHECK(Has(rig.Describe(NetTrafficView::Fields), "still being measured"));
    rig.Send(1, object, 700); // 이 구간은 자세히 재지 않는다
    rig.Advance(3 * Window);
    CHECK(rig.meter.IsDetailed());
    CHECK(Has(rig.Describe(NetTrafficView::Fields), "still being measured"));
    CHECK(FirstLine(rig.Describe(NetTrafficView::Schemas)) ==
          StringView("0.7 kbps of records over 1.00 s"));
    rig.Send(1, object, 900);
    rig.meter.SetDetailed(false);
    CHECK(rig.meter.IsDetailed());
    rig.Send(1, object, 100);
    rig.Advance(4 * Window);
    CHECK(!rig.meter.IsDetailed());
    CHECK(FirstLine(rig.Describe(NetTrafficView::Objects)) ==
          StringView("1.0 kbps of records over 1.00 s"));

    // 보낸 것이 없는 구간은 비어 있다. 앞의 구간이 섞이지 않는다.
    rig.meter.SetDetailed(true);
    rig.Advance(5 * Window);
    CHECK(FirstLine(rig.Describe(NetTrafficView::Schemas)) ==
          StringView("0.0 kbps of records over 1.00 s"));
    rig.Advance(6 * Window);
    CHECK(rig.Describe(NetTrafficView::Objects) ==
          StringView("0.0 kbps of records over 1.00 s\n"
                     "     kbps  share  records/s  bits/record  creates/s  object\n"));
}

// 되돌린 레코드의 필드는 남지 않는다.
TEST(NetTraffic_DroppedFieldsAreNotCounted) {
    ReplicationTypes types;
    MeterRig rig(types);
    rig.meter.SetDetailed(true);
    rig.Advance(0);
    const uint32 gold = FieldOf(rig.table.At(rig.writer)->Schema(), "gold");
    const NetTrafficLog::Record record{
        .connection = 1, .object = NetObjectId(1, 1), .schema = rig.writer, .bits = 100};
    rig.log.SetOn(true);
    rig.AddField(gold, 40);
    const usize kept = rig.log.FieldCount();
    rig.AddField(gold, 4000);
    rig.log.DropFields(kept);
    CHECK(rig.log.FieldCount() == 1);
    rig.log.Commit(record, kept);
    // 보낸 레코드의 것은 되돌리지 않는다.
    rig.AddField(gold, 4000);
    rig.log.DropFields(0);
    CHECK(rig.log.FieldCount() == 1);
    CHECK(!rig.log.IsEmpty());
    rig.meter.Take(rig.log);
    CHECK((rig.log.IsEmpty() && rig.log.FieldCount() == 0));
    rig.Advance(Window);
    const StringView text = rig.Describe(NetTrafficView::Fields);
    CHECK(
        Has(text, "      0.1  60.0%        1.0         60.0  ReplicatedWriter (record header)\n"));
    CHECK(Has(text, "      0.0  40.0%        1.0         40.0  ReplicatedWriter.gold\n"));
}

// 꺼진 동안에는 적지 않고, 적지 못한 레코드의 필드는 다음 레코드에 섞이지 않는다.
TEST(NetTraffic_LogKeepsRecordsApart) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    MeterRig rig(types);
    rig.meter.SetDetailed(true);
    rig.Advance(0);
    const uint32 gold = FieldOf(rig.table.At(rig.writer)->Schema(), "gold");
    const auto recordOf = [&](uint32 index, usize bits) noexcept {
        return NetTrafficLog::Record{
            .connection = 1, .object = NetObjectId(index, 1), .schema = rig.writer, .bits = bits};
    };
    rig.AddField(gold, 40);
    rig.log.Commit(recordOf(1, 100), rig.log.FieldCount());
    CHECK((rig.log.IsEmpty() && rig.log.FieldCount() == 0));

    rig.log.SetOn(true);
    rig.AddField(gold, 700);
    failing.FailFromAttempt(1);
    rig.log.Commit(recordOf(1, 1000), rig.log.FieldCount());
    failing.DisableFailure();
    CHECK(!rig.log.IsEmpty());
    rig.AddField(gold, 300);
    rig.log.Commit(recordOf(2, 1000), rig.log.FieldCount());
    rig.meter.Take(rig.log);
    rig.Advance(Window);
    const StringView text = rig.Describe(NetTrafficView::Fields);
    CHECK(Has(text, "memory ran out while measuring"));
    CHECK(Has(text, "      0.3  30.0%        1.0        300.0  ReplicatedWriter.gold\n"));
}

// 따로 적을 자리가 없는 객체도 합에는 든다.
TEST(NetTraffic_CrowdedWindowsKeepTheTotal) {
    ReplicationTypes types;
    MeterRig rig(types);
    rig.meter.SetDetailed(true);
    rig.Advance(0);
    constexpr uint32 Objects = NetTrafficMeter::MaxEntries + 4;
    for (uint32 index = 1; index <= Objects; ++index) {
        rig.Send(1, NetObjectId(index, 1), 100);
    }

    rig.Advance(Window);
    // 한 자리는 레코드 header의 것이다. 그래서 다섯이 모인다.
    const StringView text = rig.Describe(NetTrafficView::Objects);
    CHECK(FirstLine(text) == StringView("6554.0 kbps of records over 1.00 s"));
    CHECK(Has(text, "      0.5   0.0%        5.0        100.0        0.0  (not listed)\n"));
    CHECK(Has(text, "\n65516 more\n"));
    CHECK(FirstLine(rig.Describe(NetTrafficView::Fields)) ==
          StringView("6554.0 kbps of records over 1.00 s"));
    CHECK(FirstLine(rig.Describe(NetTrafficView::Schemas)) ==
          StringView("6554.0 kbps of records over 1.00 s"));
}

// 메모리가 없으면 그렇게 적고, 다음 구간은 온전하다.
TEST(NetTraffic_SurvivesFailedAllocations) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    MeterRig rig(types);
    rig.meter.SetDetailed(true);
    rig.Advance(0);
    failing.FailFromAttempt(1);
    for (uint32 index = 1; index <= 40; ++index) {
        rig.Send(1, NetObjectId(index, 1), 1000, true, 300, 200);
    }

    CHECK(failing.Attempts() > 0);
    failing.DisableFailure();
    rig.Advance(Window);
    CHECK(Has(rig.Describe(NetTrafficView::Fields), "memory ran out while measuring"));
    // 타입의 수는 할당하지 않는다.
    CHECK(FirstLine(rig.Describe(NetTrafficView::Schemas)) ==
          StringView("40.0 kbps of records over 1.00 s"));

    for (uint32 index = 1; index <= 40; ++index) {
        rig.Send(1, NetObjectId(index, 1), 1000, true, 300, 200);
    }

    rig.Advance(2 * Window);
    for (const NetTrafficView view :
         {NetTrafficView::Schemas, NetTrafficView::Objects, NetTrafficView::Fields}) {
        for (uint64 attempt = 1;; ++attempt) {
            REQUIRE(attempt < 1000);
            failing.FailOnAttempt(attempt);
            rig.text.Clear();
            const auto described = rig.meter.Describe(view, 0, rig.table, rig.text);
            const bool reached = failing.Attempts() >= attempt;
            failing.DisableFailure();
            CHECK(static_cast<bool>(described) == !reached);
            if (!reached) {
                break;
            }

            CHECK(described.Error() == ErrorCode::OutOfMemory);
        }

        CHECK(FirstLine(rig.text.View()) == StringView("40.0 kbps of records over 1.00 s"));
        CHECK(!Has(rig.text.View(), "memory ran out"));
    }
}

// 진짜 레코드로 잰다.
struct ServedTraffic {
    explicit ServedTraffic(ReplicationTypes& types) noexcept : server(types) {
        server.replication.SetTrafficDetail(true);
        server.replication.AdvanceTraffic(0);
    }

    uint32 Connect() noexcept {
        auto connection = server.replication.AddConnection(0);
        CHECK(connection);
        return connection ? connection.Value() : 0;
    }

    NetObjectId Register(ObjectHandle root) noexcept {
        auto id = server.replication.Register({.root = root}, server.context);
        CHECK(id);
        return id ? id.Value() : NetObjectId{};
    }

    // 구간을 닫고, 세 가지로 묶은 합이 모두 센 bit와 같은지 본다.
    void Close(uint32 schemas) noexcept {
        uint64 bits = 0;
        for (uint32 schema = 0; schema < schemas; ++schema) {
            bits += server.replication.Traffic(schema).bits;
        }

        server.replication.AdvanceTraffic((++windows) * Window);
        StringBuilder<64> expected(system);
        CHECK(expected.TryAppendFormat("{:.1f} kbps of records over 1.00 s",
                                       static_cast<double>(bits - counted) / 1000.0));
        counted = bits;
        for (const NetTrafficView view :
             {NetTrafficView::Schemas, NetTrafficView::Objects, NetTrafficView::Fields}) {
            CHECK(FirstLine(Describe(view)) == expected.View());
        }
    }

    StringView Describe(NetTrafficView view, uint32 connection = 0) noexcept {
        text.Clear();
        CHECK(server.replication.DescribeTraffic(view, connection, text));
        return text.View();
    }

    ServerSide server;
    SystemAllocator system;
    StringBuilder<1024> text{system};
    uint64 windows = 0;
    uint64 counted = 0;
};

// 패킷 끝에서 되돌린 레코드가 많아도 필드마다 보낸 만큼만 센다.
TEST(NetTraffic_CountsRecordsOnTheWire) {
    ReplicationTypes types;
    ServedTraffic rig(types);
    ServerSide& server = rig.server;
    ClientSide client(types);
    const uint32 connection = rig.Connect();
    RootRef<ReplicatedWriter> roots[40];
    NetObjectId ids[41];
    for (usize index = 0; index < 40; ++index) {
        roots[index] = server.Make<ReplicatedWriter>();
        REQUIRE(server.Get(roots[index]).SetSpeed(static_cast<int32>(1000 + index)));
        ids[index] = rig.Register(roots[index].Handle());
    }

    server.Pass();
    CHECK(Deliver(server, client, connection) > 2);
    rig.Close(types.table.Count());
    {
        const StringView text = rig.Describe(NetTrafficView::Schemas, connection);
        CHECK(Has(text, "       40.0")); // records/s와 creates/s
        CHECK(Has(text, "ReplicatedWriter\n"));
    }

    // 만들 때는 보이는 필드를 모두 한 번씩 쓴다.
    const NetSchema& schema =
        types.table.At(SchemaOf(types, TypeIdOf<ReplicatedWriter>()))->Schema();
    const StringView fields = rig.Describe(NetTrafficView::Fields);
    for (const NetSchemaField& field : schema.Fields()) {
        StringBuilder<64> name(rig.system);
        CHECK(name.TryAppendFormat("  ReplicatedWriter.{}\n", field.name));
        const usize end = fields.Find(name.View(), StringComparison::CaseSensitive);
        REQUIRE(end != StringView::NotFound);
        // 이름 앞은 writes/s 열 칸, 빈칸, bits/write 열두 칸이다.
        CHECK(fields.SliceBytes(end - 23, 10) == StringView("      40.0"));
    }

    // 바뀐 필드만 간다.
    REQUIRE(server.Get(roots[0]).SetSpeed(5));
    server.Pass();
    (void)Deliver(server, client, connection);
    rig.Close(types.table.Count());
    CHECK(Has(rig.Describe(NetTrafficView::Fields), "ReplicatedWriter.speed\n"));
    CHECK(!Has(rig.Describe(NetTrafficView::Fields), "ReplicatedWriter.rank\n"));

    // 한 패킷에 들지 않아 메시지로 간 것도 센다.
    auto bag = server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(server.Get(bag).order.TryPushBack(value));
    }

    ids[40] = rig.Register(bag.Handle());
    server.Pass();
    (void)Deliver(server, client, connection, NetMaxBodyBytes); // 가장 큰 패킷에도 들지 않는다
    const uint32 bags = SchemaOf(types, TypeIdOf<ReplicatedInventory>());
    CHECK(server.replication.Traffic(bags).large == 1);
    rig.Close(types.table.Count());
    CHECK(Has(rig.Describe(NetTrafficView::Fields), "ReplicatedInventory.order\n"));
    CHECK(HasConverged(server, client, connection, ids));
}

// 나간 연결의 번호를 다음 연결이 써도 섞이지 않는다.
TEST(NetTraffic_ReusedConnectionNumbersStartEmpty) {
    ReplicationTypes types;
    ServedTraffic rig(types);
    ServerSide& server = rig.server;
    ClientSide first(types);
    const uint32 connection = rig.Connect();
    auto root = server.Make<ReplicatedWriter>();
    (void)rig.Register(root.Handle());
    server.Pass();
    (void)Deliver(server, first, connection);
    server.replication.RemoveConnection(connection);
    REQUIRE(rig.Connect() == connection);
    rig.Close(types.table.Count());
    CHECK(FirstLine(rig.Describe(NetTrafficView::Objects, connection)) ==
          StringView("0.0 kbps of records over 1.00 s"));
    CHECK(Has(rig.Describe(NetTrafficView::Objects), "ReplicatedWriter\n"));
    const auto unknown =
        server.replication.DescribeTraffic(NetTrafficView::Objects, connection + 1, rig.text);
    CHECK((!unknown && unknown.Error() == ErrorCode::NotFound));
}

// 써 보았지만 보내지 못한 큰 레코드의 필드가 다음에 보낸 것에 섞이지 않는다.
TEST(NetTraffic_LargeRecordsThatStayAreNotCounted) {
    ReplicationTypes types;
    ServedTraffic rig(types);
    ServerSide& server = rig.server;
    ClientSide client(types);
    const uint32 connection = rig.Connect();
    auto bag = server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 400; ++value) {
        REQUIRE(server.Get(bag).order.TryPushBack(value));
    }

    auto writer = server.Make<ReplicatedWriter>();
    const NetObjectId bagId = rig.Register(bag.Handle());
    const NetObjectId ids[] = {bagId, rig.Register(writer.Handle())};
    TestMessages messages(types.allocator);
    const auto send = [&]() noexcept {
        return server.replication.SendLargeRecords(connection, messages, server.context);
    };
    int32 speed = 0;
    const auto passSmall = [&]() noexcept {
        REQUIRE(server.Get(writer).SetSpeed(++speed));
        server.Pass();
        TestPacket packet;
        WritePacket(server, connection, packet, NetMaxBodyBytes);
        CHECK((packet.itemCount != 0 && !packet.more));
        CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
        Resolve(server, connection, packet, true);
    };
    passSmall();
    rig.Close(types.table.Count());

    // 대기열에 자리가 없어 기다리는 것과, 너무 커서 보내지 않는 것이다.
    const NetMessageRoom rooms[] = {{.now = 1000, .largest = NetMaxReliableMessageBytes},
                                    {.now = 1000, .largest = 1000}};
    for (const NetMessageRoom& room : rooms) {
        messages.room = room;
        CHECK((send() == 0 && messages.attempts == 0));
        passSmall();
        rig.Close(types.table.Count());
        const StringView fields = rig.Describe(NetTrafficView::Fields);
        CHECK((Has(fields, "ReplicatedWriter.speed\n") && !Has(fields, "ReplicatedInventory")));
    }

    CHECK(server.stats.Total(StatReplOversize) == 1);

    // 다시 바뀌면 보낸다. 그때에만 센다.
    REQUIRE(server.Get(bag).order.TryPushBack(1));
    passSmall();
    messages.room = {.now = NetMaxReliableMessageBytes, .largest = NetMaxReliableMessageBytes};
    CHECK((send() == 1 && messages.DeliverNext(server, client, connection)));
    rig.Close(types.table.Count());
    CHECK(Has(rig.Describe(NetTrafficView::Fields), "ReplicatedInventory.order\n"));
    CHECK(HasConverged(server, client, connection, ids));
}

} // namespace net_traffic_meter_tests_file
} // namespace rocks::net::test
