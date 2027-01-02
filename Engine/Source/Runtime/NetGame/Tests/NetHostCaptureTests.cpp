#include "NetGameTestSupport.h"
#include "NetWorldReceiverTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Text/String.h>
#include <NetReplication/NetSchemaNames.h>
#include <NetReplication/NetStateNotes.h>
#include <NetTransport/NetCapture.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 호스트가 연결에 이름 표를 주고, 월드가 바뀌어도 캡처를 풀 수 있는지다(Docs/Design/GameNetworking
// 7.66절). 월드를 옮기면 접속자가 끊기므로 월드마다 새 접속자가 온다.
#if ROCKS_WITH_NET_CAPTURE
namespace rocks::net::test::net_host_capture_tests_file {

using namespace net_game;
using rocks::test::config::ScratchTree;

namespace {

// 쪽지의 필드를 그 패킷이 가리키는 표로 푼다.
struct Notes final : public NetCaptureVisitor {
    void OnNames(uint32 number, Span<const uint8> content) noexcept override {
        REQUIRE((number == ++tables && number <= MaxTables));
        CHECK(names[number - 1].TryRead(content));
    }

    void OnPacket(const NetCapturedPacket& packet) noexcept override {
        cut += packet.isNotesCut ? 1 : 0;
        if (packet.notes.IsEmpty()) {
            return;
        }

        REQUIRE((packet.direction == NetCaptureDirection::Sent && packet.namesNumber <= tables));
        NetPacketNoteReader frames(packet.notes);
        uint32 offset = 0;
        Span<const uint8> note;
        while (frames.Next(offset, note)) {
            REQUIRE(offset < packet.body.Size());
            NetMessageNoteHead head;
            if (packet.body[offset] == static_cast<uint8>(NetFrameKind::Message)) {
                CHECK(head.Read(note));
            }

            if (packet.namesNumber != 0) {
                CountScores(packet.namesNumber - 1, note);
            } else {
                // 접속의 답처럼 표를 받기 전에 나간 메시지다. 순번과 크기만 있다.
                CHECK(note.IsEmpty());
            }
        }

        CHECK(!frames.HasFailed());
    }

    void CountScores(uint32 table, Span<const uint8> content) noexcept {
        NetStateNoteReader reader(content, LongestBits);
        NetStateNote note;
        while (reader.Next(note)) {
            if (note.kind != NetNoteKind::Field) {
                continue;
            }

            const NetNamedType* type = names[table].TypeAt(note.schema);
            REQUIRE((type != nullptr && note.number < type->fields.Size()));
            scores[table] += type->fields[note.number].name == StringView("score") ? 1 : 0;
        }

        CHECK(!reader.HasFailed());
    }

    static constexpr uint32 MaxTables = 4;
    // 쪽지의 자리는 본문이나 큰 메시지의 것이다. 여기서는 본문과 견주지 않는다.
    static constexpr usize LongestBits = usize{1} << 24;
    NetSchemaNames names[MaxTables];
    uint32 scores[MaxTables] = {};
    uint32 tables = 0;
    uint32 cut = 0;
};

struct Server {
    explicit Server(StringView ringBytes) noexcept : table(NetMode::DedicatedServer) {
        auto made = SharedPtr<ConsoleText>::TryMake(NetAllocator());
        REQUIRE((made && scratch.Make()));
        console = Move(made.Value());
        settings.Set("net.capture.directory", StringView(scratch.root, scratch.length));
        settings.Set("net.capture.ring_bytes", ringBytes);
        settings.Set("net.capture.notes", "true");
        settings.Set("net.server.port", "7777");
        table.config.settings = &settings.fixture.Context();
        REQUIRE(table.Start());
    }

    StringView Run(StringView line) noexcept {
        console->text.Clear();
        CHECK(settings.fixture.Context().ExecuteConsoleLine(line, console));
        CHECK(settings.fixture.Context().Sync());
        return console->text.View();
    }

    // 객체 하나를 세워 값을 몇 번 바꾼다.
    void Play() noexcept {
        const ObjectHandle actor = SpawnReplicated(table);
        for (int32 score = 1; score <= 5; ++score) {
            SetScore(*table.Current(), actor, score);
            table.Run(10);
        }
    }

    void Join() noexcept {
        PeerClient& peer = table.Join(joined++);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    }

    // 다른 World로 옮겨 접속자가 나가면 새 접속자를 들인다.
    void ChangeWorld(StringView world) noexcept {
        PeerClient& left = table.peers[joined - 1];
        REQUIRE(table.Open(world));
        REQUIRE(table.RunUntil([&]() noexcept { return left.closed == 1; }));
        Join();
    }

    void Read(StringView path, Notes& notes) noexcept {
        Array<uint8> bytes(NetAllocator());
        bool existed = false;
        REQUIRE(
            (ReadWholeFile(platform::PhysicalFileSystem(), path, usize{1} << 24, bytes, existed) &&
             existed));
        CHECK(TryReadNetCapture(bytes.View(), notes));
    }

    ScratchTree scratch;
    SettingsTable settings;
    SharedPtr<ConsoleText> console;
    Table table;
    uint32 joined = 0;
};

// 폴더에 있는 캡처 파일 하나의 경로다.
struct OnlyFile {
    explicit OnlyFile(const ScratchTree& scratch) noexcept {
        const StringView folder(scratch.root, scratch.length);
        (void)platform::PhysicalFileSystem().EnumerateDirectory(
            scratch.root, folder.ByteCount(),
            [](const platform::DirectoryEntry& entry, void* context) noexcept {
                auto& self = *static_cast<OnlyFile*>(context);
                ++self.count;
                self.name.Clear();
                return self.name.TryAppend(StringView(entry.name, entry.nameBytes)).IsOk();
            },
            this);
        CHECK(path.TryAppendFormat("{}/{}", folder, name.View()));
    }

    StringBuilder<> name{NetAllocator()};
    StringBuilder<> path{NetAllocator()};
    uint32 count = 0;
};

} // namespace

// 연속 캡처는 월드의 표보다 오래 산다. 파일에는 월드마다의 표가 있고 패킷은 저마다 그때의 것으로
// 풀린다. ring은 몇 tick의 것만 쥐므로 앞 월드의 표는 그 사이에 놓인다.
TEST(NetHostCapture_ContinuousCaptureOutlivesWorlds) {
    Server server("16384");
    server.Join();
    CHECK(server.Run("net.capture start") == StringView("capturing\n"));
    server.Play();
    server.ChangeWorld("Harbor");
    server.Play();
    server.ChangeWorld("Arena");
    server.Play();

    const StringView reply = server.Run("net.capture stop");
    constexpr StringView Wrote("wrote ");
    REQUIRE((reply.StartsWith(Wrote) && reply.EndsWith("\n")));
    Notes notes;
    server.Read(reply.SliceBytes(Wrote.ByteCount(), reply.ByteCount() - Wrote.ByteCount() - 1),
                notes);
    CHECK((notes.tables == 3 && notes.cut == 0));
    for (uint32 table = 0; table < 3; ++table) {
        CHECK(notes.scores[table] >= 5);
    }
}

// 비정상으로 끝난 연결의 dump는 그 월드의 표로 풀린다. 쪽지를 끈 뒤의 것에는 쪽지가 없으므로 그때의
// 다섯은 세이지 않는다.
TEST(NetHostCapture_ADumpReadsItsOwnWorld) {
    Server server("1048576");
    server.Join();
    server.Play();
    server.ChangeWorld("Harbor");
    server.Play();
    server.settings.Set("net.capture.notes", "false");
    server.table.Run(2);
    server.Play();
    server.table.peers[1].stalled = true;
    NetEndpoint& endpoint = server.table.Host().ServerSession()->Endpoint();
    REQUIRE(server.table.RunUntil([&]() noexcept { return endpoint.ConnectionCount() == 0; },
                                  60 * Second));

    const OnlyFile file(server.scratch);
    REQUIRE(file.count == 1);
    Notes notes;
    server.Read(file.path.View(), notes);
    CHECK((notes.tables == 1 && notes.cut == 0));
    CHECK((notes.scores[0] >= 5 && notes.scores[0] < 10));
}

} // namespace rocks::net::test::net_host_capture_tests_file
#endif
