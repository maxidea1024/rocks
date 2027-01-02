#include <Base/InitializerList.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetCommandlets/NetReportCommandlet.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetSchemaNames.h>
#include <NetReplication/NetStateNotes.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetMessageHead.h>
#include <NetTransport/NetPacketWriter.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 캡처의 쪽지로 만드는 보고다(Docs/Design/GameNetworking 7.67절).
namespace rocks::net::test {
namespace net_report_notes_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;
// 표의 타입 번호다.
constexpr uint32 Door = 0;
constexpr uint32 Lamp = 1;

void WriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 타입 둘의 이름 표다: Door(open은 풀 수 있는 bool, label은 아닌 것, RPC Slam)과 Lamp(glow).
// isSwapped면 두 타입의 번호가 바뀐다. 다른 월드의 표다.
Array<uint8> MakeNames(bool isSwapped) noexcept {
    Array<uint8> bytes(NetAllocator());
    ByteWriter writer(bytes);
    const auto field = [&](StringView name, NetValueForm form) noexcept {
        const bool isReadable = form == NetValueForm::Bool;
        WriteText(writer, name);
        writer.WriteU8(static_cast<uint8>(form));
        writer.WriteU8(isReadable ? 1 : 0);
        if (isReadable) {
            writer.WriteU8(0);
            writer.WriteU8(0);
        }
    };
    const auto door = [&]() noexcept {
        WriteText(writer, "Door");
        writer.WriteU32LE(2);
        field("open", NetValueForm::Bool);
        field("label", NetValueForm::String);
        writer.WriteU32LE(1);
        WriteText(writer, "Door::Slam");
    };
    const auto lamp = [&]() noexcept {
        WriteText(writer, "Lamp");
        writer.WriteU32LE(1);
        field("glow", NetValueForm::Bool);
        writer.WriteU32LE(0);
    };
    writer.WriteU32LE(2);
    if (isSwapped) {
        lamp();
        door();
    } else {
        door();
        lamp();
    }

    CHECK(!writer.Failed());
    return bytes;
}

// 캡처 하나를 만든다.
class Recorder {
public:
    Recorder() noexcept
        : worlds_{NetCaptureNames(MakeNames(false)), NetCaptureNames(MakeNames(true))} {
        writer.Begin({.tickRate = 60, .buildId = "b"});
        AddConnection(4);
    }

    void AddConnection(uint32 id) noexcept {
        writer.AddConnection({.id = id, .startNs = 0, .address = "a"});
    }

    // 상태 frame 하나를 담은 패킷이다. 본문은 모두 1인 bit고 쪽지는 fill이 적는다.
    template <class Fill>
    void State(Fill&& fill, NetFrameKind kind = NetFrameKind::State) noexcept {
        Body body;
        NetBitWriter& bits = body.packet.BeginFrame(kind);
        for (uint32 index = 0; index < StateBytes; ++index) {
            bits.WriteBits(0xFF, 8);
        }

        CHECK(body.packet.EndFrame());
        Array<uint8> note(NetAllocator());
        NetStateNoteWriter items(note);
        fill(items);
        CHECK(!items.HasFailed());
        NetPacketNotes notes;
        notes.Add(0, note.View());
        Send(body, notes.View());
    }

    // 큰 레코드의 조각이다. 조각마다 레코드를, 0번에는 안의 것도 싣는다.
    void Chunk(uint32 sequence, uint32 fragment, uint32 count, usize byteCount) noexcept {
        Body body;
        NetBitWriter& bits = body.packet.BeginFrame(NetFrameKind::Message);
        NetMessageHead{.sequence = sequence, .fragment = fragment, .fragmentCount = count}.Write(
            bits);
        for (usize index = 0; index < byteCount; ++index) {
            bits.WriteBits(0xFF, 8);
        }

        CHECK(body.packet.EndFrame());
        uint8 head[NetMessageNoteHead::ByteCount];
        NetMessageNoteHead{.sequence = sequence, .byteCount = 200}.Write(head);
        Array<uint8> note(NetAllocator());
        CHECK(note.TryAppend(Span<const uint8>(head)));
        NetStateNoteWriter items(note);
        items.AddRecord({.start = 8,
                         .bits = 1'500,
                         .object = NetObjectId(9, 1),
                         .schema = Lamp,
                         .action = NetNotedAction::Create});
        if (fragment == 0) {
            items.AddPart(0, Lamp);
            items.AddField(0, 40, 1);
        }

        NetPacketNotes notes;
        notes.Add(0, note.View());
        Send(body, notes.View());
    }

    // 지금까지 보낸 것 가운데 largest부터 64개의 결말이다.
    void Ack(uint16 largest, uint64 mask) noexcept {
        Body body;
        NetAckFrame ack;
        ack.largest = largest;
        ack.mask[0] = mask;
        ack.Write(body.packet.BeginFrame(NetFrameKind::Ack));
        CHECK(body.packet.EndFrame());
        NetCapturedPacket packet = Next(body.packet.Body());
        packet.direction = NetCaptureDirection::Received;
        packet.number = received_++;
        writer.AddPacket(packet);
    }

    // 본문과 쪽지를 그대로 담는다. 틀린 것을 만들 때 쓴다.
    void Raw(Span<const uint8> body, Span<const uint8> notes) noexcept {
        NetCapturedPacket packet = Next(body);
        packet.direction = NetCaptureDirection::Sent;
        packet.number = number++;
        packet.isNotesCut = isCut;
        packet.isGuarded = isGuarded;
        packet.notes = isCut ? Span<const uint8>() : notes;
        packet.names = isCut ? nullptr : names == nullptr ? &worlds_[world] : names;
        writer.AddPacket(packet);
    }

    // 거듭 불러도 같다. 부른 뒤에는 더하지 않는다.
    Span<const uint8> Finish() noexcept {
        if (file_.IsEmpty()) {
            auto file = writer.TryFinish();
            CHECK(file);
            file_ = file ? file.Value() : Span<const uint8>();
        }

        return file_;
    }

    static constexpr uint32 StateBytes = 30;
    NetCaptureWriter writer;
    uint32 connection = 4;
    // 이름 표다. 0이나 1이다.
    uint32 world = 0;
    // 있으면 world 대신 쓴다. Finish까지 살아 있어야 한다.
    const NetCaptureNames* names = nullptr;
    uint64 timeMs = 100;
    uint64 number = 0;
    bool isCut = false;
    bool isGuarded = false;

private:
    struct Body {
        uint8 bytes[512] = {};
        NetPacketWriter packet{Span<uint8>(bytes), NetMaxPacketItems};
    };

    NetCapturedPacket Next(Span<const uint8> body) noexcept {
        NetCapturedPacket packet;
        packet.connection = connection;
        packet.timeNs = timeMs * Millisecond;
        packet.tick = static_cast<uint32>(timeMs);
        packet.body = body;
        packet.datagramBytes = static_cast<uint16>(packet.body.Size() + 29);
        timeMs += 10;
        return packet;
    }

    void Send(const Body& body, Span<const uint8> notes) noexcept {
        Raw(body.packet.Body(), notes);
    }

    NetCaptureNames worlds_[2];
    uint64 received_ = 0;
    Span<const uint8> file_;
};

// Door 하나를 갱신한 레코드다: 100 bit 가운데 open 1, label 20, RPC 30.
void UpdateDoor(NetStateNoteWriter& items, uint32 door = Door) noexcept {
    items.AddRecord({.start = 10, .bits = 100, .object = NetObjectId(7, 3), .schema = door});
    items.AddPart(0, door);
    items.AddField(0, 20, 1);
    items.AddField(1, 21, 20);
    items.AddRpc({.start = 60, .bits = 30, .schema = door, .part = 0, .isReliable = true});
}

bool Holds(StringView text, StringView needle) noexcept {
    if (text.Find(needle, StringComparison::CaseSensitive) != IndexNone) {
        return true;
    }

    printf("report lacks '%.*s':\n%.*s\n", static_cast<int>(needle.ByteCount()), needle.Data(),
           static_cast<int>(text.ByteCount()), text.Data());
    return false;
}

String Report(Span<const uint8> file, const NetReportOptions& options) noexcept {
    StringBuilder<> text(NetAllocator());
    const auto written = WriteNetReport(file, options, text);
    if (!written) {
        printf("%s\n", ErrorCodeName(written.Error()));
    }

    CHECK(written);
    String result(NetAllocator());
    CHECK(result.TryAssign(text.View()));
    return result;
}

Span<const uint8> BytesOf(const String& text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.View().Data()),
                             text.View().ByteCount());
}

} // namespace

// 월드마다 번호가 달라도 이름으로 모은다. 레코드의 bit는 필드와 RPC와 머리로 나뉜다.
TEST(NetReportNotes_TablesAreByName) {
    Recorder recorder;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    recorder.world = 1;
    recorder.State([](NetStateNoteWriter& items) noexcept {
        UpdateDoor(items, 1); // 이 월드에서는 1이 Door다
        items.AddRecord({.start = 120,
                         .bits = 40,
                         .object = NetObjectId(8, 1),
                         .schema = 0,
                         .action = NetNotedAction::Destroy});
    });
    // 표에 없는 타입, 모르는 타입, 표에 없는 필드와 RPC다.
    recorder.State([](NetStateNoteWriter& items) noexcept {
        items.AddRecord({.start = 0, .bits = 50, .object = NetObjectId(1, 0), .schema = 77});
        items.AddPart(0, 1);
        items.AddField(9, 10, 5);
        items.AddRpc({.start = 20, .bits = 6, .schema = 1, .part = 0, .number = 5});
        items.AddRpc({.start = 26, .bits = 4, .isReliable = true, .isEmpty = true});
        items.AddRecord({.start = 50, .bits = 8, .object = NetObjectId(2, 0)});
    });
    const Span<const uint8> file = recorder.Finish();
    const String text = Report(file, {});
    CHECK(Holds(text.View(), "notes: 3 of 3 sent packets (100.00%), 0 cut, 0 unreadable"));
    CHECK(Holds(text.View(), "explained: 99 of 99 state B (100.00%), 0 of 0 message B"));
    CHECK(Holds(text.View(), "1 connections, 0.020 connection seconds"));
    // 레코드, 생성, 파괴, bit, 필드, RPC, 머리, 평균, 다시 보낸 것이다.
    CHECK(Holds(text.View(), "  Door 2 0 0 200 42 60 98 100.0 0\n"));
    CHECK(Holds(text.View(), "  Lamp 1 0 1 40 0 0 40 40.0 0\n"));
    CHECK(Holds(text.View(), "  (unknown) 2 0 0 58 5 10 43 29.0 0\n"));
    CHECK(Holds(text.View(), "  field Door open 2 2 1.0\n"));
    CHECK(Holds(text.View(), "  field Door label 2 40 20.0\n"));
    CHECK(Holds(text.View(), "  rpc Door Door::Slam 2 60 30.0\n"));
    CHECK(Holds(text.View(), "  field Door (unknown) 1 5 5.0\n"));
    CHECK(Holds(text.View(), "  rpc Door (unknown) 1 6 6.0\n"));
    CHECK(Holds(text.View(), "  rpc (empty sequence) 1 4 4.0\n"));
    CHECK(Holds(text.View(), "datagram sizes")); // 요약에 더한 것이다

    const String notes = Report(file, {.showNotes = true, .top = 1});
    CHECK(Holds(notes.View(), "  and 2 more\n"));
    CHECK(Holds(notes.View(), "  Door 2 "));
    CHECK(notes.View().Find("Lamp", StringComparison::CaseSensitive) == IndexNone);
    CHECK(notes.View().Find("datagram", StringComparison::CaseSensitive) == IndexNone);

    const String csv = Report(file, {.format = NetReportFormat::Csv, .showNotes = true, .top = 1});
    CHECK(Holds(csv.View(), "type,\"Lamp\",,1,0,1,40,0,0,40,0\n"));
    CHECK(Holds(csv.View(), "rpc,\"Door\",\"Door::Slam\",2,,,60,,,,\n"));
    const String seconds = Report(file, {.format = NetReportFormat::Csv});
    CHECK(Holds(seconds.View(), "second,sent_packets"));
}

// 조각의 bit는 처음 본 것만 타입의 것이고, 레코드는 조각 0을 처음 볼 때 센다.
TEST(NetReportNotes_ResentPartsAreApart) {
    Recorder recorder;
    recorder.Chunk(5, 0, 2, 120);
    recorder.Chunk(5, 1, 2, 80);
    recorder.Chunk(5, 0, 2, 120);
    recorder.Chunk(1'029, 1, 2, 60); // wire의 순번은 5와 같다
    recorder.connection = 6;
    recorder.AddConnection(6);
    recorder.Chunk(5, 0, 2, 120); // 다른 연결의 것이다
    const Span<const uint8> file = recorder.Finish();
    const String text = Report(file, {.showNotes = true});
    // (120 + 80 + 60 + 120) * 8, 레코드 둘의 길이 1500, 다시 보낸 것 120 * 8이다.
    CHECK(Holds(text.View(), "  Lamp 2 2 0 3040 2 0 2998 1500.0 960\n"));
    CHECK(Holds(text.View(), "  field Lamp glow 2 2 1.0\n"));
    CHECK(Holds(text.View(), "2 connections"));

    // 다시 보낸 byte는 거듭 온 조각 하나의 것이다.
    const auto bytesOf = [](Span<const uint8> capture, StringView key) noexcept {
        const String json = Report(capture, {.format = NetReportFormat::Json});
        JsonDocument document(NetAllocator());
        CHECK(document.Parse(json.View()).Succeeded());
        return document.Root().Find("notes").Find(key).TryGetUInt64().Value();
    };
    Recorder one;
    one.Chunk(5, 0, 2, 120);
    const uint64 bytes = bytesOf(one.Finish(), "messageBytes");
    CHECK((bytes > 120 && bytesOf(file, "resentMessageBytes") == bytes));
}

// 값은 조각 0의 것만 본문에서 찾는다. 다른 조각의 본문은 메시지의 처음이 아니다.
TEST(NetReportNotes_LaterPartsDoNotShowValues) {
    Recorder recorder;
    uint8 bytes[64] = {};
    NetPacketWriter body{Span<uint8>(bytes), NetMaxPacketItems};
    NetBitWriter& bits = body.BeginFrame(NetFrameKind::Message);
    NetMessageHead{.sequence = 5, .fragment = 1, .fragmentCount = 2}.Write(bits);
    bits.WriteBits(0xFF, 8);
    REQUIRE(body.EndFrame());
    uint8 head[NetMessageNoteHead::ByteCount];
    NetMessageNoteHead{.sequence = 5, .byteCount = 200}.Write(head);
    Array<uint8> note(NetAllocator());
    REQUIRE(note.TryAppend(Span<const uint8>(head)));
    NetStateNoteWriter items(note);
    items.AddRecord({.start = 0, .bits = 100, .object = NetObjectId(9, 1), .schema = Lamp});
    items.AddPart(0, Lamp);
    items.AddField(0, 2, 1);
    NetPacketNotes notes;
    notes.Add(0, note.View());
    recorder.Raw(body.Body(), notes.View());
    CHECK(Holds(Report(recorder.Finish(), {.showPacket = true}).View(), "    2+1 field: glow\n"));
}

// 쪽지가 일부에만 있는 캡처를 전체로 읽지 않게 한다.
TEST(NetReportNotes_TellsWhatIsMissing) {
    Recorder recorder;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    recorder.isCut = true;
    recorder.State([](NetStateNoteWriter&) noexcept {});
    recorder.isCut = false;
    recorder.isGuarded = true;
    // frame 밖을 가리키는 쪽지다. 앞의 옳은 레코드도 세지 않는다.
    recorder.State([](NetStateNoteWriter& items) noexcept {
        UpdateDoor(items);
        items.AddRecord({.start = 200, .bits = 999, .object = NetObjectId(1, 0), .schema = Door});
    });
    recorder.isGuarded = false;
    // 객체가 레코드 밖에 있는 클라이언트의 RPC다.
    recorder.State(
        [](NetStateNoteWriter& items) noexcept {
            items.AddRpc({.start = 4,
                          .bits = 12,
                          .object = NetObjectId(7, 3),
                          .schema = Door,
                          .part = 0,
                          .isLoose = true});
        },
        NetFrameKind::Rpc);
    const Span<const uint8> file = recorder.Finish();
    const String text = Report(file, {.showNotes = true});
    CHECK(Holds(text.View(), "notes: 3 of 4 sent packets (75.00%), 1 cut, 1 unreadable frames, "
                             "1 guarded packets"));
    CHECK(Holds(text.View(), "explained: 66 of 132 state B (50.00%)"));
    CHECK(Holds(text.View(), "  Door 1 0 0 100 21 30 49 100.0 0\n"));
    CHECK(Holds(text.View(), "  rpc Door Door::Slam 2 42 21.0\n"));

    Recorder silent;
    silent.isCut = true;
    silent.State([](NetStateNoteWriter&) noexcept {});
    const String none = Report(silent.Finish(), {.showNotes = true});
    CHECK(Holds(none.View(), "does not tell objects, fields and RPCs apart"));
}

// 읽지 못한 쪽지는 모두 센다. 상태 frame이 아닌 것의 쪽지를 상태의 설명으로 세지 않는다.
TEST(NetReportNotes_EveryDamagedNoteIsCounted) {
    Recorder recorder;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    uint8 bytes[64] = {};
    NetPacketWriter message{Span<uint8>(bytes), NetMaxPacketItems};
    NetBitWriter& bits = message.BeginFrame(NetFrameKind::Message);
    NetMessageHead{.sequence = 5, .fragment = 0, .fragmentCount = 1}.Write(bits);
    bits.WriteBits(0xFF, 8);
    REQUIRE(message.EndFrame());
    Array<uint8> record(NetAllocator());
    NetStateNoteWriter items(record);
    items.AddRecord({.start = 0, .bits = 0, .object = NetObjectId(7, 3), .schema = Door});
    const auto add = [&](const NetPacketWriter& body, uint32 offset,
                         Span<const uint8> note) noexcept {
        NetPacketNotes notes;
        notes.Add(offset, note);
        recorder.Raw(body.Body(), notes.View());
    };
    add(message, 0, Span<const uint8>(bytes, 4)); // 쪽지의 머리가 잘렸다
    add(message, 1, record.View());               // frame의 시작이 아니다
    uint8 head[NetMessageNoteHead::ByteCount];
    NetMessageNoteHead{.sequence = 5, .byteCount = 0x2000'0002}.Write(head);
    Array<uint8> huge(NetAllocator());
    REQUIRE((huge.TryAppend(Span<const uint8>(head)) && huge.TryAppend(record.View())));
    add(message, 0, huge.View()); // 메시지가 낼 수 없는 크기다
    uint8 ackBytes[64] = {};
    NetPacketWriter ack{Span<uint8>(ackBytes), NetMaxPacketItems};
    NetAckFrame{}.Write(ack.BeginFrame(NetFrameKind::Ack));
    REQUIRE(ack.EndFrame());
    add(ack, 0, record.View()); // 쪽지를 적지 않는 frame이다
    uint8 wrongBytes[64] = {};
    NetPacketWriter wrong{Span<uint8>(wrongBytes), NetMaxPacketItems};
    NetBitWriter& wrongBits = wrong.BeginFrame(NetFrameKind::Message);
    wrongBits.WriteBits(5, NetMessageHead::SequenceBits);
    wrongBits.WriteBits(0b10, 2); // 비밀이 아니고, 조각이 하나뿐인데 나눴다고 적었다
    wrongBits.WriteBits(0, 2 * NetMessageHead::FragmentBits);
    REQUIRE(wrong.EndFrame());
    add(wrong, 0, huge.View()); // 메시지의 머리가 틀렸다
    const Span<const uint8> file = recorder.Finish();
    const String text = Report(file, {.showNotes = true});
    CHECK(Holds(text.View(), "0 cut, 5 unreadable frames"));
    CHECK(Holds(text.View(), "explained: 33 of 33 state B (100.00%), 0 of "));
    CHECK(Holds(text.View(), "  Door 1 0 0 100 "));
    for (const uint64 number : {uint64{1}, uint64{3}, uint64{4}, uint64{5}}) {
        CHECK(Holds(Report(file, {.showPacket = true, .packetNumber = number}).View(),
                    "    the rest of the notes is unreadable\n"));
    }
}

// frame의 시작이 아닌 자리의 쪽지는 버리고, 뒤의 온전한 것은 읽는다.
TEST(NetReportNotes_AStrayNoteDoesNotHideTheNext) {
    Recorder recorder;
    uint8 bytes[64] = {};
    NetPacketWriter packet{Span<uint8>(bytes), NetMaxPacketItems};
    for (uint32 frame = 0; frame < 2; ++frame) {
        packet.BeginFrame(NetFrameKind::State).WriteBits(0xFF, 8);
        REQUIRE(packet.EndFrame());
    }

    Array<uint8> record(NetAllocator());
    NetStateNoteWriter items(record);
    items.AddRecord({.start = 0, .bits = 8, .object = NetObjectId(7, 3), .schema = Door});
    NetPacketNotes notes;
    notes.Add(1, record.View());
    notes.Add(packet.Body().Size() / 2, record.View());
    recorder.Raw(packet.Body(), notes.View());
    const String text = Report(recorder.Finish(), {.showNotes = true});
    CHECK(Holds(text.View(), "0 cut, 1 unreadable frames"));
    CHECK(Holds(text.View(), "  Door 1 0 0 8 "));
}

// 객체 없이 가는 RPC는 앞 레코드의 것이 아니다. 레코드의 bit에 넣지 않고 RPC의 수에는 센다.
TEST(NetReportNotes_LooseCallsAreNotPartOfARecord) {
    String rows[2] = {String(NetAllocator()), String(NetAllocator())};
    for (const bool hasCall : {false, true}) {
        Recorder recorder;
        recorder.State([&](NetStateNoteWriter& items) noexcept {
            items.AddRecord({.start = 0, .bits = 50, .object = NetObjectId(7, 3), .schema = Door});
            if (hasCall) {
                items.AddRpc({.start = 60,
                              .bits = 20,
                              .object = NetObjectId(7, 3),
                              .schema = Door,
                              .part = 0,
                              .isLoose = true});
            }
        });
        const String text = Report(recorder.Finish(), {.showNotes = true});
        CHECK(Holds(text.View(), "  rpc Door Door::Slam 1 20 ") == hasCall);
        const usize start = text.View().Find("\n  Door ", StringComparison::CaseSensitive);
        REQUIRE(start != IndexNone);
        const StringView rest = text.View().SliceBytes(start + 1, text.ByteCount() - start - 1);
        REQUIRE(rows[hasCall ? 1 : 0].TryAssign(
            rest.SliceBytes(0, rest.Find("\n", StringComparison::CaseSensitive))));
    }

    CHECK(rows[0].View() == rows[1].View());
}

// 앞부분을 온전한 것처럼 보이지 않는다.
TEST(NetReportNotes_AnObjectTellsItsDamagedNotes) {
    Recorder recorder;
    recorder.State([](NetStateNoteWriter& items) noexcept {
        UpdateDoor(items);
        items.AddRecord({.start = 200, .bits = 999, .object = NetObjectId(1, 0), .schema = Door});
    });
    const Span<const uint8> file = recorder.Finish();
    NetReportOptions options;
    options.showObject = true;
    options.objectIndex = 7;
    CHECK(Holds(Report(file, options).View(), "    the rest of the notes is unreadable\n"));
    options.format = NetReportFormat::Csv;
    CHECK(Holds(Report(file, options).View(),
                "4,1,0.000,100,0,unknown,,,,damaged,,,\"the rest of the notes is unreadable\"\n"));
    options.format = NetReportFormat::Json;
    const String json = Report(file, options);
    JsonDocument document(NetAllocator());
    REQUIRE(document.Parse(json.View()).Succeeded());
    CHECK(document.Root().At(0).Find("notesUnreadable").GetBool());
    CHECK(Holds(Report(file, {.format = NetReportFormat::Csv, .showPacket = true}).View(),
                "4,sent,0,0,,damaged,\"the rest of the notes is unreadable\"\n"));

    Recorder broken;
    const uint8 garbage[] = {0xFF, 0xFF, 0xFF};
    broken.isCut = true;
    broken.Raw(Span<const uint8>(garbage), {});
    CHECK(
        Holds(Report(broken.Finish(), {.format = NetReportFormat::Csv, .showPacket = true}).View(),
              "4,sent,0,,,malformed,\"after "));
}

// 클라이언트가 비운 순번도 그 객체의 것이다.
TEST(NetReportNotes_AnObjectShowsItsEmptySequences) {
    Recorder recorder;
    recorder.State(
        [](NetStateNoteWriter& items) noexcept {
            items.AddRpc({.start = 4,
                          .bits = 12,
                          .object = NetObjectId(7, 3),
                          .isReliable = true,
                          .isEmpty = true,
                          .isLoose = true});
        },
        NetFrameKind::Rpc);
    const Span<const uint8> file = recorder.Finish();
    CHECK(Holds(Report(file, {.showObject = true, .objectIndex = 7}).View(),
                "    4+12 reliable (empty sequence) on 7.3\n"));
    const String json =
        Report(file, {.format = NetReportFormat::Json, .showObject = true, .objectIndex = 7});
    JsonDocument document(NetAllocator());
    REQUIRE(document.Parse(json.View()).Succeeded());
    const JsonValue item = document.Root().At(0).Find("notes").At(0);
    CHECK(item.Find("object").TryGetUInt64().Value() == 7);
    CHECK(!document.Root().At(0).Find("notesUnreadable").GetBool());
}

// 이름 표의 번호는 월드의 차례가 아니다. 연결의 월드는 시각 차례로 나온다.
TEST(NetReportNotes_WorldsComeInTimeOrder) {
    Recorder recorder;
    recorder.world = 1; // 이 월드의 표가 파일의 1번이 된다
    recorder.timeMs = 500;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items, 1); });
    recorder.AddConnection(6);
    recorder.connection = 6;
    recorder.world = 0;
    recorder.timeMs = 100;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    recorder.world = 1;
    recorder.timeMs = 600;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items, 1); });
    const String text = Report(recorder.Finish(), {.showObject = true, .objectIndex = 7});
    const usize early = text.View().Find("connection #6 world 2", StringComparison::CaseSensitive);
    const usize late = text.View().Find("connection #6 world 1", StringComparison::CaseSensitive);
    CHECK((early != IndexNone && late != IndexNone && early < late));
}

// 푸는 이름 표의 합에 상한이 있고, 같은 내용은 하나로 친다.
TEST(NetReportNotes_NameTablesHaveALimit) {
    const auto garbageOf = [](uint8 first) noexcept {
        Array<uint8> bytes(NetAllocator());
        CHECK(bytes.TryResize(NetMaxCaptureNamesBytes));
        bytes[0] = first;
        bytes[3] = 0xFF; // 타입의 수가 틀렸다
        return bytes;
    };
    const NetCaptureNames first(garbageOf(1));
    const NetCaptureNames second(garbageOf(2));
    const NetCaptureNames same(MakeNames(false));
    const NetCaptureNames late(MakeNames(true));
    Recorder recorder;
    const auto update = [](NetStateNoteWriter& items) noexcept { UpdateDoor(items); };
    recorder.State(update);
    for (const NetCaptureNames* names : {&first, &second, &same}) {
        recorder.names = names;
        recorder.State(update);
    }

    const String text = Report(recorder.Finish(), {.showNotes = true});
    // 첫 표와 상한 안의 틀린 표 뒤에 둘째는 넘치지만, 첫 표와 같은 것은 읽힌다.
    CHECK(Holds(text.View(), "  2 name tables are damaged or beyond the size limit"));
    CHECK(Holds(text.View(), "  Door 2 0 0 200 "));
    CHECK(Holds(text.View(), "  (unknown) 2 0 0 200 "));

    Recorder full;
    for (const NetCaptureNames* names : {&first, &second, &late}) {
        full.names = names;
        full.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items, 1); });
    }

    const String beyond = Report(full.Finish(), {.showNotes = true});
    CHECK(Holds(beyond.View(), "  3 name tables are damaged or beyond the size limit"));
    CHECK(Holds(beyond.View(), "  (unknown) 3 0 0 300 "));

    // 내용이 같은 둘째는 상한을 다시 쓰지 않는다. 쓰면 마지막 표의 자리가 없다.
    const NetCaptureNames again(garbageOf(1));
    Recorder twice;
    for (const NetCaptureNames* names : {&first, &again, &late}) {
        twice.names = names;
        twice.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items, 1); });
    }

    const String shared = Report(twice.Finish(), {.showNotes = true});
    CHECK(Holds(shared.View(), "  2 name tables are damaged or beyond the size limit"));
    CHECK(Holds(shared.View(), "  Door 1 0 0 100 "));
}

// 줄에 넣을 긴 글을 만들다 메모리가 모자라도 잘린 보고를 내지 않는다.
TEST(NetReportNotes_LongNamesAreNotCut) {
    char name[400];
    for (char& letter : name) {
        letter = 'n';
    }

    Array<uint8> bytes(NetAllocator());
    ByteWriter writer(bytes);
    writer.WriteU32LE(1);
    WriteText(writer, StringView(name, sizeof(name)));
    writer.WriteU32LE(0);
    writer.WriteU32LE(0);
    REQUIRE(!writer.Failed());
    const NetCaptureNames names(Move(bytes));
    Recorder recorder;
    recorder.names = &names;
    recorder.State([](NetStateNoteWriter& items) noexcept {
        items.AddRecord({.start = 0, .bits = 50, .object = NetObjectId(7, 3), .schema = 0});
    });
    const Span<const uint8> file = recorder.Finish();
    SystemAllocator system;
    const NetReportOptions kinds[] = {{.showObject = true, .objectIndex = 7}, {.showPacket = true}};
    for (const NetReportOptions& options : kinds) {
        const String whole = Report(file, options);
        CHECK(Holds(whole.View(), StringView(name, sizeof(name))));
        bool isDone = false;
        for (uint64 attempt = 1; !isDone; ++attempt) {
            REQUIRE(attempt < 2'000);
            rocks::test::NFailAllocator failing(system);
            ScopedNetAllocatorOverride scope(failing);
            StringBuilder<> ignored(system);
            failing.FailOnAttempt(attempt);
            const auto written = WriteNetReport(file, options, ignored);
            isDone = failing.Attempts() < attempt;
            failing.DisableFailure();
            CHECK((written ? ignored.View() == whole.View()
                           : !isDone && written.Error() == ErrorCode::OutOfMemory));
        }
    }
}

// 이름 표가 틀려도 나머지는 읽는다.
TEST(NetReportNotes_WrongNamesAreUnknown) {
    Array<uint8> garbage(NetAllocator());
    REQUIRE(garbage.TryPushBack(uint8{9}));
    const NetCaptureNames names(Move(garbage));
    Array<uint8> note(NetAllocator());
    NetStateNoteWriter items(note);
    UpdateDoor(items);
    NetPacketNotes notes;
    notes.Add(0, note.View());
    uint8 bytes[64] = {};
    NetPacketWriter body{Span<uint8>(bytes), NetMaxPacketItems};
    NetBitWriter& bits = body.BeginFrame(NetFrameKind::State);
    for (uint32 index = 0; index < 30; ++index) {
        bits.WriteBits(0, 8);
    }

    REQUIRE(body.EndFrame());
    NetCapturedPacket packet;
    packet.connection = 4;
    packet.direction = NetCaptureDirection::Sent;
    packet.body = body.Body();
    packet.notes = notes.View();
    packet.names = &names;
    NetCaptureWriter writer;
    writer.Begin({});
    writer.AddPacket(packet);
    const auto file = writer.TryFinish();
    REQUIRE(file);
    CHECK(Holds(Report(file.Value(), {}).View(), "  (unknown) 1 0 0 100 21 30 49 100.0 0\n"));
    CHECK(Holds(Report(file.Value(), {.showPacket = true}).View(), "update 7.3 (unknown)\n"));
}

TEST(NetReportNotes_APacketShowsItsItems) {
    Recorder recorder;
    recorder.State([](NetStateNoteWriter& items) noexcept {
        items.AddRecord({.start = 10,
                         .bits = 100,
                         .object = NetObjectId(7, 3),
                         .schema = Door,
                         .action = NetNotedAction::Create,
                         .isController = true});
        items.AddPart(0, Door);
        items.AddField(0, 20, 1);
        items.AddField(1, 21, 20);
        items.AddPart(NetObjectReference::AddedPart + 5, Lamp);
        items.AddField(0, 50, 1);
        items.AddRpc({.start = 60, .bits = 30, .schema = Door, .part = 0, .isReliable = true});
    });
    recorder.Chunk(5, 0, 2, 120);
    recorder.Chunk(5, 1, 2, 80);
    const Span<const uint8> file = recorder.Finish();
    const String text = Report(file, {.showPacket = true, .packetNumber = 0});
    CHECK(Holds(text.View(), "    10+100 record: create 7.3 Door, to its controller\n"));
    CHECK(Holds(text.View(), "    20+1 field: open = true\n"));
    CHECK(Holds(text.View(), "    21+20 field: label = 0xfffff\n"));
    CHECK(Holds(text.View(), " part: part added 5 Lamp\n"));
    CHECK(Holds(text.View(), "    50+1 field: glow = true\n"));
    CHECK(Holds(text.View(), "    60+30 rpc: reliable Door::Slam\n"));
    // 값은 그것을 담은 조각에만 있다. 레코드는 조각마다 있다.
    CHECK(Holds(Report(file, {.showPacket = true, .packetNumber = 1}).View(),
                "    40+1 field: glow = true\n"));
    CHECK(Holds(Report(file, {.showPacket = true, .packetNumber = 2}).View(),
                "    8+1500 record: create 9.1 Lamp\n"));

    const String csv =
        Report(file, {.format = NetReportFormat::Csv, .showPacket = true, .packetNumber = 0});
    CHECK(Holds(csv.View(), "4,sent,0,0,,field,\"20+1 open = true\"\n"));
    const String json =
        Report(file, {.format = NetReportFormat::Json, .showPacket = true, .packetNumber = 0});
    JsonDocument document(NetAllocator());
    REQUIRE(document.Parse(json.View()).Succeeded());
    const JsonValue frame = document.Root().At(0).Find("frames").At(0);
    const JsonValue notes = frame.Find("notes");
    REQUIRE((notes.IsArray() && notes.Size() == 8));
    CHECK(notes.At(0).Find("action").GetString() == StringView("create"));
    CHECK((notes.At(0).Find("controller").GetBool() &&
           notes.At(0).Find("object").TryGetUInt64().Value() == 7));
    CHECK(notes.At(2).Find("value").GetString() == StringView("true"));
    CHECK(notes.At(5).Find("addedPart").TryGetUInt64().Value() == 5);
    CHECK(notes.At(7).Find("name").GetString() == StringView("Door::Slam"));
}

// 도착했는지는 그 번호를 덮는 ACK가 있을 때만 안다.
TEST(NetReportNotes_AnObjectIsFollowed) {
    Recorder recorder;
    const auto update = [](NetStateNoteWriter& items) noexcept { UpdateDoor(items); };
    const auto other = [](NetStateNoteWriter& items) noexcept {
        items.AddRecord({.start = 0, .bits = 9, .object = NetObjectId(7, 4), .schema = Lamp});
        items.AddRecord({.start = 9, .bits = 9, .object = NetObjectId(8, 3), .schema = Lamp});
    };
    recorder.State(update); // 0번은 어느 ACK도 덮지 않는다
    recorder.number = 100;
    recorder.State(update);       // 100: 도착
    recorder.State(update);       // 101: 손실
    recorder.State(other);        // 102: 도착
    recorder.Ack(102, 0b10);      // 102와 100
    recorder.Chunk(5, 0, 2, 120); // 103: 다른 객체
    recorder.world = 1;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items, 1); }); // 104
    const Span<const uint8> file = recorder.Finish();

    NetReportOptions options;
    options.showObject = true;
    options.objectIndex = 7;
    options.hasGeneration = true;
    options.objectGeneration = 3;
    const String text = Report(file, options);
    CHECK(Holds(text.View(), "connection #4 world 1\n"));
    CHECK(Holds(text.View(), "0.000 s tick 100 packet 0 unknown\n"));
    CHECK(Holds(text.View(), "packet 100 delivered\n"));
    CHECK(Holds(text.View(), "packet 101 lost\n"));
    CHECK(Holds(text.View(), "connection #4 world 2\n"));
    CHECK(Holds(text.View(), "packet 104 unknown\n"));
    CHECK(Holds(text.View(), "    20+1 open = true\n"));
    for (const StringView absent : {StringView("Lamp"), StringView("packet 102")}) {
        CHECK(text.View().Find(absent, StringComparison::CaseSensitive) == IndexNone);
    }

    // 세대를 정하지 않으면 그 번호를 쓴 모두다.
    options.hasGeneration = false;
    CHECK(Holds(Report(file, options).View(), "update 7.4 Lamp\n"));

    options.objectIndex = 9;
    CHECK(Holds(Report(file, options).View(), "packet 103 unknown, message 5 part 1/2\n"));
    options.format = NetReportFormat::Csv;
    CHECK(Holds(Report(file, options).View(), ",103,unknown,5,1,2,field,40,1,\"glow = true\"\n"));
    options.format = NetReportFormat::Json;
    const String json = Report(file, options);
    JsonDocument document(NetAllocator());
    REQUIRE(document.Parse(json.View()).Succeeded());
    REQUIRE(document.Root().Size() == 1);
    CHECK(document.Root().At(0).Find("parts").TryGetUInt64().Value() == 2);
    CHECK(document.Root().At(0).Find("notes").Size() == 3);

    options.objectIndex = 10;
    StringBuilder<> none(NetAllocator());
    CHECK(WriteNetReport(file, options, none).Error() == ErrorCode::NotFound);

    // 요약의 손실도 덮인 것만 센다: 101 하나다.
    CHECK(Holds(Report(file, {}).View(), "delivered 2 lost 1 "));
}

namespace {

// seconds초 동안 초마다 Door를 count번 갱신하고 Lamp를 creates번 만든다. 마지막에 하나를 더 보내
// 기간이 꼭 맞게 한다.
String Traffic(uint32 connections, uint32 seconds, uint32 count, uint32 creates,
               NetReportFormat format, Recorder& recorder) noexcept {
    for (uint32 id = 10; id < 10 + connections; ++id) {
        recorder.connection = id;
        recorder.AddConnection(id);
        for (uint32 second = 0; second <= seconds; ++second) {
            recorder.timeMs = 1'000 * uint64{second + 1};
            recorder.State([&](NetStateNoteWriter& items) noexcept {
                for (uint32 at = 0; second < seconds && at < count; ++at) {
                    items.AddRecord({.start = at * 20,
                                     .bits = 20,
                                     .object = NetObjectId(1, 0),
                                     .schema = Door});
                }

                for (uint32 at = 0; second < seconds && at < creates; ++at) {
                    items.AddRecord({.start = 200 + at * 8,
                                     .bits = 8,
                                     .object = NetObjectId(2, 0),
                                     .schema = Lamp,
                                     .action = NetNotedAction::Create});
                }

                if (second == seconds) {
                    items.AddRecord({.start = 0, .bits = 4, .object = NetObjectId(3, 0)});
                }
            });
        }
    }

    return Report(recorder.Finish(), {.format = format});
}

} // namespace

// 연결의 수가 달라도 연결·초로 견준다. 캡처와 그것의 JSON은 같은 것이다.
TEST(NetReportNotes_TwoCapturesAreCompared) {
    Recorder first;
    Recorder second;
    const String before = Traffic(1, 4, 2, 1, NetReportFormat::Json, first);
    const String now = Traffic(4, 2, 4, 2, NetReportFormat::Json, second);
    const Span<const uint8> beforeFile = first.Finish();
    const Span<const uint8> nowFile = second.Finish();
    String texts[4] = {String(NetAllocator()), String(NetAllocator()), String(NetAllocator()),
                       String(NetAllocator())};
    for (uint32 mode = 0; mode < 4; ++mode) {
        texts[mode] =
            Report((mode & 1) != 0 ? BytesOf(now) : nowFile,
                   {.showDiff = true, .before = (mode & 2) != 0 ? BytesOf(before) : beforeFile});
        CHECK(texts[mode].View() == texts[0].View());
    }

    const StringView text = texts[0].View();
    CHECK(Holds(text, "earlier: 1 connections, 4.000 connection seconds"));
    CHECK(Holds(text, "later: 4 connections, 8.000 connection seconds"));
    CHECK(Holds(text, "warning: the connection counts are far apart\n"));
    CHECK(text.Find("create records are", StringComparison::CaseSensitive) == IndexNone);
    // 초마다 40 bit가 80 bit로 늘었고, 하나의 크기는 같다.
    CHECK(Holds(text, "  Door 5.0 10.0 +100.0%; 20.0 20.0 same\n"));
    CHECK(Holds(text, "  Lamp 1.0 2.0 +100.0%; 8.0 8.0 same\n"));

    const String csv =
        Report(nowFile, {.format = NetReportFormat::Csv, .showDiff = true, .before = beforeFile});
    CHECK(Holds(csv.View(), "type,\"Door\",\"\",5.000,10.000,20.000,20.000\n"));
    const String json =
        Report(nowFile, {.format = NetReportFormat::Json, .showDiff = true, .before = beforeFile});
    JsonDocument document(NetAllocator());
    REQUIRE(document.Parse(json.View()).Succeeded());
    CHECK(document.Root().Find("warnings").Size() == 1);
    CHECK(document.Root().Find("types").At(0).Find("name").GetString() == StringView("Door"));
}

// 쪽지가 든 비율이 다른 둘은 견줄 수 없다고 알린다.
TEST(NetReportNotes_UnevenNotesAreWarned) {
    const auto update = [](NetStateNoteWriter& items) noexcept { UpdateDoor(items); };
    Recorder whole;
    whole.State(update);
    Recorder cut;
    cut.State(update);
    cut.isCut = true;
    cut.State(update);
    const StringView warning = "warning: the shares of packets with notes are far apart\n";
    const Span<const uint8> before = whole.Finish();
    const String text = Report(cut.Finish(), {.showDiff = true, .before = before});
    CHECK(Holds(text.View(), warning));
    const String same = Report(before, {.showDiff = true, .before = before});
    CHECK(same.View().Find(warning, StringComparison::CaseSensitive) == IndexNone);
}

TEST(NetReportNotes_DifferencesAreExplained) {
    // 1초가 안 되는 캡처는 하나마다의 bit만 견준다. 생성의 비율이 다르면 알린다.
    Recorder shortOne;
    shortOne.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    Recorder joining;
    joining.Chunk(5, 0, 2, 120);
    const Span<const uint8> before = shortOne.Finish();
    const Span<const uint8> now = joining.Finish();
    const String text = Report(now, {.showDiff = true, .before = before});
    CHECK(Holds(text.View(), "warning: a capture is shorter than one connection second"));
    CHECK(Holds(text.View(), "warning: the shares of create records are far apart"));
    CHECK(Holds(text.View(), "  Lamp - 1500.0 new\n"));
    CHECK(Holds(text.View(), "  Door 100.0 - gone\n"));
    CHECK(Holds(text.View(), "  Door Door::Slam 30.0 - gone\n"));
    const String csv =
        Report(now, {.format = NetReportFormat::Csv, .showDiff = true, .before = before});
    CHECK(Holds(csv.View(), "type,\"Lamp\",\"\",,,,1500.000\n"));

    Recorder silent;
    silent.isCut = true;
    silent.State([](NetStateNoteWriter&) noexcept {});
    const String none = Report(now, {.showDiff = true, .before = silent.Finish()});
    CHECK(Holds(none.View(), "warning: the earlier capture has no notes\n"));

    // 연결 하나를 고르는 것은 지금 것에만 든다.
    Recorder both;
    both.Chunk(5, 0, 2, 120);
    both.AddConnection(6);
    both.connection = 6;
    both.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    const String one = Report(both.Finish(), {.connection = 6, .showDiff = true, .before = before});
    CHECK(Holds(one.View(), "  Door 100.0 100.0 same\n"));
    CHECK(one.View().Find("Lamp", StringComparison::CaseSensitive) == IndexNone);

    StringBuilder<> ignored(NetAllocator());
    const String json = Report(before, {.format = NetReportFormat::Json});
    CHECK(WriteNetReport(BytesOf(json), {.connection = 4, .showDiff = true, .before = before},
                         ignored)
              .Error() == ErrorCode::InvalidArgument);
}

// 조각 0이 밀려난 메시지만 있으면 수를 모르므로 평균도 모른다. 0으로 견주지 않는다.
TEST(NetReportNotes_UnknownAveragesAreNotZero) {
    Recorder first;
    first.Chunk(5, 1, 2, 80);
    first.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    Recorder second;
    second.Chunk(5, 0, 2, 120);
    second.State([](NetStateNoteWriter& items) noexcept {
        items.AddRecord({.start = 0, .bits = 90, .object = NetObjectId(7, 3), .schema = Door});
    });
    const Span<const uint8> before = first.Finish();
    const Span<const uint8> now = second.Finish();
    CHECK(Holds(Report(before, {.showNotes = true}).View(), "  Lamp 0 0 0 640 0 0 0 - 0\n"));
    const String text = Report(now, {.showDiff = true, .before = before});
    CHECK(Holds(text.View(), "  Lamp - 1500.0 unknown\n"));
    // 모르는 것이 달라진 것보다 앞에 오지 않는다.
    CHECK(text.View().Find("  Door 100.0 90.0 -10.0%", StringComparison::CaseSensitive) <
          text.View().Find("  Lamp - ", StringComparison::CaseSensitive));
    const String csv =
        Report(now, {.format = NetReportFormat::Csv, .showDiff = true, .before = before});
    CHECK(Holds(csv.View(), "type,\"Lamp\",\"\",,,,1500.000\n"));
    CHECK(Holds(csv.View(), "warning,\"a capture is shorter than one connection second: bytes per "
                            "second are not compared\",\"\",,,,\n"));
    const String json =
        Report(now, {.format = NetReportFormat::Json, .showDiff = true, .before = before});
    JsonDocument document(NetAllocator());
    REQUIRE(document.Parse(json.View()).Succeeded());
    const JsonValue lamp = document.Root().Find("types").At(1);
    CHECK(lamp.Find("name").GetString() == StringView("Lamp"));
    CHECK((!lamp.Find("earlierBitsEach").IsValid() && lamp.Find("laterBitsEach").IsValid()));
}

// 남이 준 JSON도 읽는다. 빠지거나 틀린 것은 오류고, 메모리가 없으면 그렇다고 한다.
TEST(NetReportNotes_WrongReportsAreErrors) {
    Recorder recorder;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    recorder.Chunk(5, 0, 2, 120);
    const Span<const uint8> file = recorder.Finish();
    const String json = Report(file, {.format = NetReportFormat::Json});
    const auto errorOf = [&](StringView text) noexcept {
        StringBuilder<> ignored(NetAllocator());
        const Span<const uint8> before(reinterpret_cast<const uint8*>(text.Data()),
                                       text.ByteCount());
        const auto written = WriteNetReport(file, {.showDiff = true, .before = before}, ignored);
        return written ? ErrorCode::None : written.Error();
    };
    CHECK(errorOf(json.View()) == ErrorCode::None);
    StringBuilder<> marked(NetAllocator()); // Windows의 셸이 저장한 것이다
    REQUIRE((marked.TryAppend("\xEF\xBB\xBF") && marked.TryAppend(json.View())));
    CHECK(errorOf(marked.View()) == ErrorCode::None);
    for (const StringView wrong :
         {StringView("{"), StringView("{}"), StringView("{\"notes\": 3}"),
          StringView("{\"notes\": {}}"), StringView("  "), StringView("")}) {
        CHECK(errorOf(wrong) == ErrorCode::CorruptData);
    }

    // 열쇠나 값 하나를 바꾼 것이다.
    const StringView changes[][2] = {
        {"\"sentPackets\": 2,\n    \"notedPackets\"", "\"sentPackets\": -2,\n    \"notedPackets\""},
        {"\"notedPackets\"", "\"notedPacket\""},
        {"\"connectionSeconds\": 0.01", "\"connectionSeconds\": -0.01"},
        {"\"headBits\"", "\"headBit\""},
        {"\"rpc\": true", "\"rpc\": 1"},
        {"\"name\": \"open\"", "\"name\": \"label\""}, // 같은 것이 둘이다
        {"\"name\": \"Lamp\"", "\"name\": \"Door\""},
    };
    for (const auto& change : changes) {
        const usize at = json.View().Find(change[0], StringComparison::CaseSensitive);
        REQUIRE(at != IndexNone);
        StringBuilder<> changed(NetAllocator());
        const usize end = at + change[0].ByteCount();
        REQUIRE(changed.TryAppend(json.View().SliceBytes(0, at)));
        REQUIRE(changed.TryAppend(change[1]));
        REQUIRE(changed.TryAppend(json.View().SliceBytes(end, json.View().ByteCount() - end)));
        CHECK(errorOf(changed.View()) == ErrorCode::CorruptData);
    }

    SystemAllocator system;
    const NetReportOptions kinds[] = {
        {},
        {.format = NetReportFormat::Json},
        {.showObject = true, .objectIndex = 7},
        {.showPacket = true, .packetNumber = 0},
        {.format = NetReportFormat::Json, .showPacket = true},
        {.format = NetReportFormat::Csv, .showDiff = true, .before = file},
        {.showDiff = true, .before = BytesOf(json)},
        {.showDiff = true, .before = file}};
    for (const NetReportOptions& options : kinds) {
        const String whole = Report(file, options);
        bool isDone = false;
        for (uint64 attempt = 1; !isDone; ++attempt) {
            REQUIRE(attempt < 2'000);
            rocks::test::NFailAllocator failing(system);
            ScopedNetAllocatorOverride scope(failing);
            StringBuilder<> ignored(system);
            failing.FailOnAttempt(attempt);
            const auto written = WriteNetReport(file, options, ignored);
            isDone = failing.Attempts() < attempt;
            failing.DisableFailure();
            // 잘린 보고를 온전한 것처럼 내지 않는다.
            CHECK((written ? ignored.View() == whole.View()
                           : !isDone && written.Error() == ErrorCode::OutOfMemory));
        }
    }
}

// 바뀐 byte 하나마다 끝나고, 읽을 수 있거나 오류다. 범위 밖을 읽지 않는다.
TEST(NetReportNotes_DamagedCapturesEnd) {
    Recorder recorder;
    recorder.State([](NetStateNoteWriter& items) noexcept { UpdateDoor(items); });
    recorder.Chunk(5, 0, 2, 20);
    recorder.Ack(1, 1);
    const Span<const uint8> file = recorder.Finish();
    Array<uint8> damaged(NetAllocator());
    REQUIRE(damaged.TryAppend(file));
    const NetReportOptions kinds[] = {
        {.format = NetReportFormat::Json},
        {.showObject = true, .objectIndex = 7},
        {.format = NetReportFormat::Json, .showPacket = true, .packetNumber = 0},
        {.showPacket = true, .packetNumber = 1},
        {.showDiff = true, .before = file}};
    for (usize at = 0; at < file.Size(); ++at) {
        for (const uint8 flip : {uint8{0xFF}, uint8{1}}) {
            damaged[at] = static_cast<uint8>(file[at] ^ flip);
            for (const NetReportOptions& options : kinds) {
                StringBuilder<> ignored(NetAllocator());
                const auto written = WriteNetReport(damaged.View(), options, ignored);
                CHECK((written || written.Error() == ErrorCode::CorruptData ||
                       written.Error() == ErrorCode::Unsupported ||
                       written.Error() == ErrorCode::NotFound));
            }

            damaged[at] = file[at];
        }
    }
}

} // namespace net_report_notes_tests_file
} // namespace rocks::net::test
