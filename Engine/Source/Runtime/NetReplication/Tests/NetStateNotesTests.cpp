#include "NetRpcEventTestSupport.h"
#include "NetStateNoteChecks.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetStateNotes.h>
#include <TestSupport/NFailAllocator.h>

// 캡처의 쪽지다(Docs/Design/GameNetworking 7.65·7.66절). 여기 있는 것 말고도 이 모듈의 모든 시험이
// 패킷과 메시지를 쓸 때마다 쪽지가 본문과 맞는지 본다(NetStateNoteChecks.h).
namespace rocks::net::test {
namespace net_state_notes_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

namespace {

constexpr uint32 Unknown = NetStateNote::Unknown;
constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

bool IsSame(const NetStateNote& left, const NetStateNote& right) noexcept {
    return left.kind == right.kind && left.start == right.start && left.bits == right.bits &&
           left.object == right.object && left.schema == right.schema && left.part == right.part &&
           left.action == right.action && left.isController == right.isController &&
           left.number == right.number && left.isReliable == right.isReliable &&
           left.isEmpty == right.isEmpty && left.isLoose == right.isLoose;
}

bool Reads(Span<const uint8> bytes, Span<const NetStateNote> expected, usize bits) noexcept {
    NetStateNoteReader reader(bytes, bits);
    NetStateNote note;
    for (const NetStateNote& each : expected) {
        if (!reader.Next(note) || !IsSame(note, each)) {
            return false;
        }
    }

    return !reader.Next(note) && !reader.HasFailed();
}

bool IsRefused(Span<const uint8> bytes, usize bits = 1000) noexcept {
    NetStateNoteReader reader(bytes, bits);
    NetStateNote note;
    while (reader.Next(note)) {
    }

    return reader.HasFailed() && !reader.Next(note);
}

uint32 FieldOf(const NetNamedType& type, StringView name) noexcept {
    for (uint32 field = 0; field < type.fields.Size(); ++field) {
        if (type.fields[field].name == name) {
            return field;
        }
    }

    CHECK(false);
    return 0;
}

// 쪽지에서 이 이름의 필드를 찾아 값을 글로 쓴다. 없으면 거짓이다.
bool DescribeField(const ServerSide& server, const TestPacket& packet, StringView name,
                   StringBuilderBase& out) noexcept {
    NetFrameReader frames(packet.Body());
    NetFrameView frame;
    while (frames.Next(frame) && frame.kind != NetFrameKind::State) {
    }

    NetStateNoteReader notes(packet.Notes(), frame.content.Size() * NetBitsPerByte);
    NetStateNote note;
    while (notes.Next(note)) {
        const NetNamedType* type = server.schemaNames.TypeAt(note.schema);
        if (note.kind == NetNoteKind::Field && type != nullptr &&
            type->fields[note.number].name == name) {
            out.Clear();
            CHECK(DescribeNetNoteValue(type->fields[note.number], note, frame.content, out));
            return true;
        }
    }

    return false;
}

} // namespace

TEST(NetStateNotes_ReadBackWhatWasWritten) {
    Array<uint8> bytes(NetAllocator());
    NetStateNoteWriter writer(bytes);
    const NetObjectId first(300, 7);
    const NetObjectId second(NetObjectId::MaxIndex, 255);
    writer.AddRecord({.start = 41,
                      .bits = 1000,
                      .object = first,
                      .schema = 3,
                      .action = NetNotedAction::Create,
                      .isController = true});
    writer.AddPart(0, 3);
    writer.AddField(0, 60, 1);
    writer.AddField(1, 61, 200);  // 이어지고 길다
    writer.AddField(64, 261, 5);  // 번호를 62개 건너뛴다
    writer.AddField(128, 300, 9); // 63개를 건너뛰고 자리도 뗀다
    writer.AddField(900, 309, 0);
    writer.AddPart(NetObjectReference::AddedPart + 9, 1);
    writer.AddField(2, 400, 8);
    // 부분이 다르면 쓰는 쪽이 부분을 대신 적는다.
    writer.AddRpc({.start = 500, .bits = 30, .schema = 3, .part = 0, .number = 4});
    writer.AddRpc({.start = 530, .bits = 9, .isReliable = true, .isEmpty = true});
    writer.AddRpc(
        {.start = 540, .bits = 10, .schema = 3, .part = 0, .number = 200, .isReliable = true});
    writer.AddRecord(
        {.start = 1041, .bits = 20, .object = second, .action = NetNotedAction::Destroy});
    writer.AddRpc({.start = 1100,
                   .bits = 300,
                   .object = first,
                   .schema = 8,
                   .part = 2,
                   .number = 1,
                   .isReliable = true,
                   .isLoose = true});
    writer.AddRpc({.start = 1400, .bits = 12, .object = second, .isEmpty = true, .isLoose = true});
    REQUIRE(!writer.HasFailed());

    const auto inside = [&](NetStateNote note) noexcept {
        note.object = first;
        note.action = NetNotedAction::Create;
        note.isController = true;
        return note;
    };
    const auto field = [&](uint32 number, uint32 start, uint32 bits) noexcept {
        return inside({.kind = NetNoteKind::Field,
                       .start = start,
                       .bits = bits,
                       .schema = 3,
                       .part = 0,
                       .number = number});
    };
    const NetStateNote expected[] = {
        inside({.start = 41, .bits = 1000, .schema = 3}),
        inside({.kind = NetNoteKind::Part, .start = 41, .schema = 3, .part = 0}),
        field(0, 60, 1),
        field(1, 61, 200),
        field(64, 261, 5),
        field(128, 300, 9),
        field(900, 309, 0),
        inside({.kind = NetNoteKind::Part,
                .start = 309,
                .schema = 1,
                .part = NetObjectReference::AddedPart + 9}),
        inside({.kind = NetNoteKind::Field,
                .start = 400,
                .bits = 8,
                .schema = 1,
                .part = NetObjectReference::AddedPart + 9,
                .number = 2}),
        inside({.kind = NetNoteKind::Part, .start = 408, .schema = 3, .part = 0}),
        inside({.kind = NetNoteKind::Rpc,
                .start = 500,
                .bits = 30,
                .schema = 3,
                .part = 0,
                .number = 4}),
        inside({.kind = NetNoteKind::Rpc,
                .start = 530,
                .bits = 9,
                .isReliable = true,
                .isEmpty = true}),
        inside({.kind = NetNoteKind::Rpc,
                .start = 540,
                .bits = 10,
                .schema = 3,
                .part = 0,
                .number = 200,
                .isReliable = true}),
        {.start = 1041, .bits = 20, .object = second, .action = NetNotedAction::Destroy},
        {.kind = NetNoteKind::Rpc,
         .start = 1100,
         .bits = 300,
         .object = first,
         .schema = 8,
         .part = 2,
         .number = 1,
         .isReliable = true,
         .isLoose = true},
        {.kind = NetNoteKind::Rpc,
         .start = 1400,
         .bits = 12,
         .object = second,
         .isEmpty = true,
         .isLoose = true},
    };
    CHECK(Reads(bytes.View(), Span<const NetStateNote>(expected), 1412));
    CHECK(IsRefused(bytes.View(), 1411)); // 마지막 것이 한 bit 나간다

    // 잘린 것과 바뀐 것에서 나온 것도 모두 내용 안이다.
    for (usize at = 0; at < bytes.Size(); ++at) {
        for (const uint8 change : {uint8{1}, uint8{0x10}, uint8{0x40}, uint8{0x80}, uint8{0xFF}}) {
            bytes[at] = static_cast<uint8>(bytes[at] ^ change);
            for (const usize size : {at + 1, bytes.Size()}) {
                NetStateNoteReader reader(bytes.View().Slice(0, size), 1412);
                NetStateNote note;
                uint64 recordEnd = 0;
                while (reader.Next(note)) {
                    CHECK(uint64{note.start} + note.bits <= 1412);
                    if (note.kind == NetNoteKind::Record) {
                        recordEnd = uint64{note.start} + note.bits;
                    } else if (!note.isLoose) {
                        CHECK(uint64{note.start} + note.bits <= recordEnd);
                    }
                }
            }

            bytes[at] = static_cast<uint8>(bytes[at] ^ change);
        }
    }
}

// 작은 필드 하나는 2 byte다. bool이 많은 타입에서 쪽지가 본문을 압도하지 않게 한다.
TEST(NetStateNotes_SmallFieldsTakeTwoBytes) {
    Array<uint8> bytes(NetAllocator());
    NetStateNoteWriter writer(bytes);
    writer.AddRecord({.start = 10, .bits = 200, .object = NetObjectId(1, 1), .schema = 0});
    writer.AddPart(0, 0);
    writer.AddField(0, 20, 1);
    const usize before = bytes.Size();
    for (uint32 field = 1; field <= 50; ++field) {
        writer.AddField(field, 20 + field, 1);
    }

    CHECK((!writer.HasFailed() && bytes.Size() == before + 100));
}

TEST(NetStateNotes_WrongNotesAreRefused) {
    const uint8 record[] = {0x81, 10, 50, 5, 1, 1};
    CHECK(!IsRefused(Span<const uint8>(record)));
    struct Case {
        uint8 bytes[24];
        usize size;
    };
    const Case cases[] = {
        {{0xE0, 0, 0}, 3},                                   // 모르는 종류
        {{0x83, 10, 50, 5, 1, 1}, 6},                        // 모르는 하는 일
        {{0x89, 10, 50, 5, 1, 1}, 6},                        // 모르는 표시
        {{0x00, 5}, 2},                                      // 레코드 밖의 필드
        {{0xA0, 0, 1}, 3},                                   // 레코드 밖의 부분
        {{0xC2, 0, 5, 1, 0, 1}, 6},                          // 레코드 밖의, 밖이라 하지 않은 RPC
        {{0xC8, 0, 5}, 3},                                   // 모르는 RPC 표시
        {{0x81, 10, 50, 5, 1, 1, 0x00, 5}, 8},               // 부분보다 앞선 필드
        {{0x81, 10, 50, 5, 1, 1, 0xC2, 0, 5, 1}, 10},        // 부분보다 앞선 RPC
        {{0x81, 10, 50, 5, 1, 1, 0xA1, 0, 1}, 9},            // 모르는 부분 표시
        {{0x81, 10, 50, 5, 1, 1, 0xA0, 0, 1, 0x00, 51}, 11}, // 레코드보다 긴 필드
        {{0x81, 10, 50, 5, 1, 1, 0xA0, 0, 1, 0x40, 51, 0}, 12},
        {{0x81, 10, 50, 5, 1, 1, 0xA0, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 1}, 13}, // 모르는 부분
        {{0x81, 10, 50, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 1, 1}, 10},             // 너무 큰 객체 번호
        {{0x81, 0x8A, 0x80, 0x80, 0x80, 0x10, 50, 5, 1, 1}, 10}, // 2^32 + 10: 자르면 옳은 수다
        {{0x81, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 50, 5, 1, 1}, 11}, // 끝나지 않는 수
        {{0x81, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 5, 1, 1}, 14},
        {{0xC6, 0, 5, 5, 1, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 1}, 12}, // 부분을 모르는 RPC
        // 레코드 밖의 RPC 뒤에는 그 레코드의 것이 더 오지 않는다.
        {{0x81, 10, 50, 5, 1, 1, 0xA0, 0, 1, 0xC5, 0, 5, 5, 1, 0x00, 1}, 16},
    };
    for (const Case& each : cases) {
        CHECK(IsRefused(Span<const uint8>(each.bytes, each.size)));
    }

    for (usize size = 1; size < sizeof(record); ++size) {
        CHECK(IsRefused(Span<const uint8>(record, size)));
    }
}

// 내용이 아무리 길다고 해도 자리는 32 bit를 넘지 않는다.
TEST(NetStateNotes_PlacesDoNotWrap) {
    const uint8 note[] = {0x81, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 1, 5, 1, 1};
    NetStateNoteReader reader(Span<const uint8>(note), usize{1} << 33);
    NetStateNote item;
    CHECK((!reader.Next(item) && reader.HasFailed()));
}

TEST(NetStateNotes_WithoutMemoryTheWriterSaysSo) {
    SystemAllocator system;
    NFailAllocator failing(system);
    bool hasFailed = true;
    for (uint64 attempt = 1; hasFailed; ++attempt) {
        REQUIRE(attempt < 50);
        Array<uint8> bytes(failing);
        failing.FailOnAttempt(attempt);
        NetStateNoteWriter writer(bytes);
        for (uint32 index = 0; index < 20; ++index) {
            writer.AddRecord({.start = index * 10, .bits = 10, .object = NetObjectId(index, 1)});
        }

        hasFailed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(writer.HasFailed() == hasFailed); // 뒤의 것이 들어가도 실패는 남는다
    }
}

// 쪽지를 켜도 wire는 한 bit도 달라지지 않는다.
TEST(NetStateNotes_TheWireDoesNotChange) {
    ReplicationTypes types;
    TestPacket packets[2][4];
    for (uint32 pass = 0; pass < 2; ++pass) {
        ServerSide server(types);
        server.takesNotes = pass == 1;
        const auto connection = server.replication.AddConnection(0);
        REQUIRE(connection);
        RootRef<ReplicatedModel> models[6];
        for (auto& model : models) {
            model = server.Make<ReplicatedModel>();
            REQUIRE(server.replication.Register({.root = model.Handle()}, server.context));
        }

        for (TestPacket& packet : packets[pass]) {
            server.Get(models[0]).health -= 3;
            server.Mark(models[0].Handle(), "health");
            server.Pass();
            WritePacket(server, connection.Value(), packet);
            CHECK((packet.noteBytes != 0) == (pass == 1 && packet.bytes != 0));
            Resolve(server, connection.Value(), packet, true);
        }
    }

    for (uint32 at = 0; at < 4; ++at) {
        const Span<const uint8> without = packets[0][at].Body();
        const Span<const uint8> with = packets[1][at].Body();
        REQUIRE((without.Size() == with.Size() && !with.IsEmpty()));
        for (usize byte = 0; byte < with.Size(); ++byte) {
            CHECK(without[byte] == with[byte]);
        }
    }
}

// 예측 필드의 값은 조종하는 쪽과 나머지의 캡처에서 저마다 그쪽이 받은 값이다.
TEST(NetStateNotes_ValuesFollowTheAudience) {
    ReplicationTypes types;
    ServerSide server(types);
    const auto controller = server.replication.AddConnection(0);
    const auto observer = server.replication.AddConnection(0);
    REQUIRE((controller && observer));
    auto root = server.Make<ReplicatedModel>();
    server.Get(root).velocity = Vec3d(1.0 / 1024.0, 2.5, 0.0);
    server.Get(root).health = 73;
    server.Get(root).stance = ReplicatedStance::Stand;
    auto id = server.replication.Register({.root = root.Handle()}, server.context);
    REQUIRE((id && server.replication.SetController(id.Value(), controller.Value())));
    server.Pass();
    SystemAllocator system;
    StringBuilder<128> text(system);
    TestPacket packet;
    WritePacket(server, controller.Value(), packet, FullPacket);
    REQUIRE(DescribeField(server, packet, "velocity", text));
    CHECK(text.View() == StringView("(0.0009765625, 2.5, 0)"));
    WritePacket(server, observer.Value(), packet, FullPacket);
    REQUIRE(DescribeField(server, packet, "velocity", text));
    CHECK(text.View() == StringView("(0, 2.5, 0)"));
    REQUIRE(DescribeField(server, packet, "health", text));
    CHECK(text.View() == StringView("73"));
    REQUIRE(DescribeField(server, packet, "stance", text)); // 열거자는 숫자다
    CHECK(text.View() == StringView("0"));
    REQUIRE(DescribeField(server, packet, "title", text)); // 풀지 않는 것이다
    CHECK(text.View().StartsWith("0x"));
}

// 등록한 타입의 모든 필드에서, 쪽지의 값은 받는 쪽이 읽은 상태를 쓴 글과 같다.
TEST(NetStateNotes_ValuesAreWhatTheClientRead) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const auto connection = server.replication.AddConnection(0);
    REQUIRE(connection);
    auto root = server.Make<ReplicatedModelChild>();
    ReplicatedModelChild& model = server.Get(root);
    model.health = 150;
    model.alertness = 0.37f;
    model.velocity = Vec3d(-12.34, 5.0, 0.25);
    model.aim = Vec3(0.6f, -0.8f, 0.0f);
    model.facing = Quat(0.5f, -0.5f, 0.5f, 0.5f);
    model.look = Rotator<double>{10.0, -20.0, 30.0};
    model.shield = -5;
    model.armored = true;
    auto id = server.replication.Register({.root = root.Handle()}, server.context);
    REQUIRE(id);
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection.Value(), packet, FullPacket);
    REQUIRE(ReadPacket(client, packet.Body()) == ErrorCode::None);
    const NetStateRef ref = client.replication.StateOf(id.Value(), 0);
    REQUIRE(ref.IsValid());
    const NetSchema& schema = client.replication.Store().Type(ref)->Schema();
    SystemAllocator system;
    uint32 compared = 0;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        const NetNamedType& named =
            *server.schemaNames.TypeAt(types.table.Find(TypeIdOf<ReplicatedModelChild>()));
        REQUIRE(named.fields[field].name == StringView(schema.Fields()[field].name));
        StringBuilder<256> noted(system);
        if (!named.fields[field].isReadable ||
            named.fields[field].form == NetValueForm::Enumeration ||
            !DescribeField(server, packet, schema.Fields()[field].name, noted)) {
            continue;
        }

        // 컨테이너가 든 struct만 도중부터 풀지 않는다.
        const bool isCut = noted.View().Contains("0x");
        CHECK(isCut == (named.fields[field].name == StringView("lastHit")));
        if (isCut) {
            continue;
        }

        StringBuilder<256> read(system);
        REQUIRE(schema.DescribeValue(field, client.replication.Store().State(ref),
                                     NetAudience::Observer, &client.references, {}, read));
        CHECK(noted.View() == read.View());
        ++compared;
    }

    CHECK(compared >= 9);
}

// 갱신의 NetDelta 필드에서는 실린 멤버만 이름과 값이 나온다.
TEST(NetStateNotes_PartialUpdatesShowTheirMembers) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const auto connection = server.replication.AddConnection(0);
    REQUIRE(connection);
    auto root = server.Make<ReplicatedMover>();
    REQUIRE(server.replication.Register({.root = root.Handle()}, server.context));
    server.Pass();
    SystemAllocator system;
    StringBuilder<256> text(system);
    TestPacket packet;
    WritePacket(server, connection.Value(), packet, FullPacket);
    REQUIRE(ReadPacket(client, packet.Body()) == ErrorCode::None);
    // 만들기에는 mask가 없고 모두 있다.
    REQUIRE(DescribeField(server, packet, "step", text));
    CHECK(text.View().StartsWith("{count: 0, place: "));
    Resolve(server, connection.Value(), packet, true);

    const auto sent = [&](StringView field) noexcept {
        server.Mark(root.Handle(), field);
        server.Pass();
        WritePacket(server, connection.Value(), packet, FullPacket);
        REQUIRE(ReadPacket(client, packet.Body()) == ErrorCode::None);
        Resolve(server, connection.Value(), packet, true);
        REQUIRE(DescribeField(server, packet, field, text));
    };
    server.Get(root).step.count = 7;
    sent("step");
    CHECK(text.View() == StringView("{count: 7}"));
    // 단위 하나에 든 멤버는 모두 나온다. 차례는 안정 ID의 것이다.
    server.Get(root).pose.mode = 3;
    sent("pose");
    CHECK(text.View() == StringView("{crouched: false, mode: 3}"));
    // 문자열부터는 풀지 않는다.
    REQUIRE(server.Get(root).pose.label.TryAssign("a"));
    sent("pose");
    CHECK(text.View().StartsWith("{label: 0x"));
}

// 같은 타입의 부분 둘과 더한 부분을 번호로 가른다.
TEST(NetStateNotes_PartsOfTheSameTypeAreApart) {
    ReplicationTypes types;
    ServerSide server(types);
    const auto connection = server.replication.AddConnection(0);
    REQUIRE(connection);
    auto root = server.Make<ReplicatedWriter>();
    auto id = server.replication.Register({.root = root.Handle()}, server.context);
    REQUIRE(id);
    RootRef<ReplicatedWriter> parts[2];
    for (auto& part : parts) {
        part = server.Make<ReplicatedWriter>();
        REQUIRE(server.replication.AddSubobject(id.Value(), part.Handle(), server.context));
    }

    server.Pass();
    TestPacket packet;
    WritePacket(server, connection.Value(), packet, FullPacket);
    NetStateNoteReader notes(packet.Notes(), 8 * FullPacket);
    NetStateNote note;
    uint32 seen[3] = {Unknown, Unknown, Unknown};
    uint32 count = 0;
    while (notes.Next(note)) {
        if (note.kind == NetNoteKind::Part) {
            REQUIRE(count < 3);
            seen[count++] = note.part;
            CHECK(note.schema == types.table.Find(TypeIdOf<ReplicatedWriter>()));
        }
    }

    CHECK((count == 3 && seen[0] == 0 && seen[1] > NetObjectReference::AddedPart));
    CHECK((seen[2] > NetObjectReference::AddedPart && seen[2] != seen[1]));
}

// 파괴 레코드에는 타입이 없지만 실려 가는 마지막 RPC와 그 타입은 있다.
TEST(NetStateNotes_DestroysCarryTheirLastCalls) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    bed.Server(object).SendTell(2);
    bed.server.replication.Unregister(object.id);
    bed.Pass();
    TestPacket packet;
    bed.Write(packet, 0, FullPacket);
    NetStateNoteReader notes(packet.Notes(), 8 * FullPacket);
    NetStateNote note;
    REQUIRE(notes.Next(note));
    CHECK((note.kind == NetNoteKind::Record && note.action == NetNotedAction::Destroy));
    CHECK((note.object == object.id && note.schema == Unknown && !note.isController));
    uint32 calls = 0;
    while (notes.Next(note)) {
        if (note.kind == NetNoteKind::Rpc) {
            ++calls;
            const NetNamedType* type = bed.server.schemaNames.TypeAt(note.schema);
            REQUIRE((type != nullptr && note.number < type->rpcs.Size()));
            CHECK(type->rpcs[note.number] == StringView("RpcEvents::Tell"));
            CHECK((note.object == object.id && note.isReliable && !note.isEmpty));
        }
    }

    CHECK((calls == 2 && !notes.HasFailed()));
    REQUIRE(bed.Read(packet) == ErrorCode::None);
    bed.Resolve(packet, true);
}

// 조종하던 객체라도 없애는 레코드에는 그 정밀도로 쓴 것이 없다.
TEST(NetStateNotes_DestroysHaveNoController) {
    ReplicationTypes types;
    ServerSide server(types);
    const auto connection = server.replication.AddConnection(0);
    REQUIRE(connection);
    auto root = server.Make<ReplicatedModel>();
    const auto id = server.replication.Register({.root = root.Handle()}, server.context);
    REQUIRE((id && server.replication.SetController(id.Value(), connection.Value())));
    for (const bool isGone : {false, true}) {
        if (isGone) {
            server.replication.Unregister(id.Value());
        }

        server.Pass();
        TestPacket packet;
        WritePacket(server, connection.Value(), packet, FullPacket);
        NetStateNoteReader notes(packet.Notes(), 8 * FullPacket);
        NetStateNote note;
        REQUIRE(notes.Next(note));
        CHECK((note.action == (isGone ? NetNotedAction::Destroy : NetNotedAction::Create)));
        CHECK(note.isController == !isGone);
        Resolve(server, connection.Value(), packet, true);
    }
}

// 한 송신에서 패킷 여럿을 쓰고 나서야 통계를 걷는다. 뒤의 패킷의 쪽지에 앞의 것의 필드가 없다.
TEST(NetStateNotes_LaterPacketsKeepToTheirOwnFields) {
    ReplicationTypes types;
    ServerSide server(types);
    const auto connection = server.replication.AddConnection(0);
    REQUIRE(connection);
    server.replication.SetTrafficDetail(true);
    server.replication.AdvanceTraffic(0);
    RootRef<ReplicatedWriter> writers[20];
    for (auto& writer : writers) {
        writer = server.Make<ReplicatedWriter>();
        REQUIRE(server.replication.Register({.root = writer.Handle()}, server.context));
    }

    server.Pass();
    REQUIRE(server.replication.TryReserveWriters(1));
    TestPacket packets[3];
    for (TestPacket& packet : packets) {
        WritePacketAs(server, 0, connection.Value(), packet, 120); // 쪽지가 본문과 맞는지도 본다
        CHECK((packet.noteBytes != 0 && !packet.isNoteCut));
    }

    server.replication.FinishWrites(&server.stats);
    for (TestPacket& packet : packets) {
        Resolve(server, connection.Value(), packet, true);
    }
}

// 통계를 끈 채로 쪽지를 적어도 송신마다 메모리를 다시 잡지 않는다. 쪽지도 끄면 놓는다.
TEST(NetStateNotes_TheFieldLogKeepsItsMemory) {
    SystemAllocator system;
    NFailAllocator counting(system);
    ScopedNetAllocatorOverride scope(counting);
    NetTrafficLog log;
    const auto write = [&](bool hasNotes) noexcept {
        const uint64 before = counting.Attempts();
        log.SetOn(false);
        log.BeginNotes(hasNotes);
        for (uint32 field = 0; field < 100; ++field) {
            log.AddField({.field = field});
        }

        CHECK(log.FieldCount() == (hasNotes ? 100 : 0));
        return counting.Attempts() - before;
    };
    CHECK(write(true) != 0);
    CHECK((write(true) == 0 && write(true) == 0 && write(false) == 0));
    CHECK(write(false) == 0);
    CHECK(write(true) != 0);
}

// 쪽지의 필드 bit를 모두 더하면 net.top이 센 것과 같다.
TEST(NetStateNotes_SumsMatchTheTraffic) {
    ReplicationTypes types;
    ServerSide server(types);
    const auto connection = server.replication.AddConnection(0);
    REQUIRE(connection);
    constexpr uint64 Window = 1'000'000'000;
    server.replication.SetTrafficDetail(true);
    server.replication.AdvanceTraffic(0);
    RootRef<ReplicatedWriter> writers[30];
    for (auto& writer : writers) {
        writer = server.Make<ReplicatedWriter>();
        REQUIRE(server.Get(writer).SetSpeed(1234));
        REQUIRE(server.replication.Register({.root = writer.Handle()}, server.context));
    }

    const uint32 schema = types.table.Find(TypeIdOf<ReplicatedWriter>());
    const NetNamedType& type = *server.schemaNames.TypeAt(schema);
    const uint32 speed = FieldOf(type, "speed");
    uint64 speedBits = 0;
    uint64 speedWrites = 0;
    uint64 recordBits = 0;
    server.Pass();
    TestPacket packet;
    uint32 packets = 0;
    do { // 작은 패킷이라 들어가지 않아 되돌린 레코드가 많다
        WritePacket(server, connection.Value(), packet, 120);
        NetStateNoteReader notes(packet.Notes(), 8 * TestPacketBytes);
        NetStateNote note;
        while (notes.Next(note)) {
            recordBits += note.kind == NetNoteKind::Record ? note.bits : 0;
            if (note.kind == NetNoteKind::Field && note.number == speed) {
                speedBits += note.bits;
                ++speedWrites;
            }
        }

        Resolve(server, connection.Value(), packet, true);
        ++packets;
    } while (packet.more && packets < 100);

    CHECK(packets > 3);
    CHECK(speedWrites == 30);
    CHECK(recordBits == server.replication.Traffic(schema).bits);
    server.replication.AdvanceTraffic(Window);
    SystemAllocator system;
    StringBuilder<1024> text(system);
    REQUIRE(server.replication.DescribeTraffic(NetTrafficView::Fields, 0, text));
    StringBuilder<64> expected(system);
    REQUIRE(expected.TryAppendFormat("{:10.1f} {:12.1f}", static_cast<double>(speedWrites),
                                     static_cast<double>(speedBits) /
                                         static_cast<double>(speedWrites)));
    const usize end = text.View().Find("  ReplicatedWriter.speed\n");
    REQUIRE((end != StringView::NotFound && end >= 23));
    CHECK(text.View().SliceBytes(end - 23, 23) == expected.View());
}

// 쪽지를 만들 메모리가 없으면 주석만 버리고 보낸 것은 그대로다.
TEST(NetStateNotes_WithoutMemoryOnlyTheNotesAreLost) {
    ReplicationTypes types;
    TestPacket expected;
    uint32 cuts = 0;
    bool hasFailed = true;
    for (uint64 attempt = 0; hasFailed; ++attempt) {
        REQUIRE(attempt < 100);
        SystemAllocator system;
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride memory(failing);
        ServerSide server(types);
        const auto connection = server.replication.AddConnection(0);
        REQUIRE(connection);
        RootRef<ReplicatedWriter> writers[4];
        for (auto& writer : writers) {
            writer = server.Make<ReplicatedWriter>();
            REQUIRE(server.replication.Register({.root = writer.Handle()}, server.context));
        }

        server.Pass();
        REQUIRE(server.replication.TryReserveWriters(1));
        TestPacket packet;
        if (attempt != 0) {
            failing.FailOnAttempt(attempt);
        }

        WritePacketAs(server, 0, connection.Value(), packet, FullPacket);
        hasFailed = attempt == 0 || failing.Attempts() >= attempt;
        failing.DisableFailure();
        server.replication.FinishWrites(&server.stats);
        if (attempt == 0) {
            CHECK(!packet.isNoteCut);
            expected = packet;
            continue;
        }

        CHECK(packet.isNoteCut == hasFailed);
        cuts += packet.isNoteCut ? 1 : 0;
        REQUIRE(packet.bytes == expected.bytes);
        for (usize byte = 0; byte < packet.bytes; ++byte) {
            CHECK(packet.body[byte] == expected.body[byte]);
        }
    }

    CHECK(cuts >= 3); // 필드의 기록, 쪽지, 주석이 저마다 메모리를 쓴다
}

// 메시지로 가는 큰 레코드도 같다. 앞의 frame에 쪽지를 적지 않았어도 메시지가 바라면 적는다.
TEST(NetStateNotes_LargeRecordsDecideForThemselves) {
    uint32 cuts = 0;
    bool hasFailed = true;
    for (uint64 attempt = 0; hasFailed; ++attempt) {
        REQUIRE(attempt < 100);
        SystemAllocator system;
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride memory(failing);
        ReplicationTypes types;
        ServerSide server(types);
        server.takesNotes = false;
        const auto connection = server.replication.AddConnection(0);
        REQUIRE(connection);
        auto root = server.Make<ReplicatedInventory>();
        for (int32 value = 0; value < 500; ++value) {
            REQUIRE(server.Get(root).order.TryPushBack(value));
        }

        REQUIRE(server.replication.Register({.root = root.Handle()}, server.context));
        server.Pass();
        TestPacket packet;
        WritePacket(server, connection.Value(), packet, FullPacket);
        CHECK(packet.bytes == 0);
        TestMessages messages(system);
        messages.schemas = &server;
        if (attempt != 0) {
            failing.FailOnAttempt(attempt);
        }

        const usize sent =
            server.replication.SendLargeRecords(connection.Value(), messages, server.context);
        hasFailed = attempt == 0 || failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (sent == 0) {
            CHECK(hasFailed); // 본문을 쓸 메모리가 없었다. 다음에 간다
            continue;
        }

        CHECK(messages.IsFrontNoteCut() == (attempt != 0 && hasFailed));
        if (messages.IsFrontNoteCut()) {
            ++cuts;
            continue;
        }

        uint32 fields = 0;
        NetStateNoteReader items(messages.FrontNotes(), messages.Front().Size() * NetBitsPerByte);
        for (NetStateNote item; items.Next(item);) {
            fields += item.kind == NetNoteKind::Field ? 1 : 0;
        }

        CHECK((!items.HasFailed() && fields != 0));
    }

    CHECK(cuts >= 3); // 필드의 기록과 쪽지다
}

} // namespace net_state_notes_tests_file
} // namespace rocks::net::test
