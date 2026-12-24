#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/LocalChannel.h>
#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <SparksDebugLink/DebugLinkConnection.h>
#include <SparksDebugLink/DebugLinkServer.h>
#include <TestSupport/Test.h>

// 디버그 통로 시험이다(Docs/Design/SparksDebugger.ko.md 5.2절, DB4). 서버와 adapter를 한 프로세스에
// 둔다. 순서는 큐 신호로 만든다(시간에 기대지 않는다).
#if ROCKS_PLATFORM_WINDOWS || ROCKS_PLATFORM_MAC
using namespace rocks;
using namespace rocks::sparks;
namespace debug_link_tests_file {

namespace {

constexpr uint32 PatienceMs = 60'000;

class Receiver final : public DebugLinkReceiver {
public:
    bool OnReceived(StringView message) noexcept override {
        if (message != "pause") {
            return false;
        }

        paused.Signal();
        return true;
    }

    void OnQueued() noexcept override {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        ++queued_;
        changed_.NotifyAll();
    }

    // 큐에 모두 count번 들어갈 때까지 기다린다.
    bool WaitQueued(uint32 count) noexcept {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        while (queued_ < count) {
            if (changed_.Wait(mutex_, PatienceMs) != platform::WaitResult::Signaled) {
                return false;
            }
        }

        return true;
    }

    // 서버를 닫은 뒤 센 수를 버린다. 닫는 동안 끊겼다는 알림이 들어갔을 수도, 아닐 수도 있다.
    void Forget() noexcept {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        queued_ = 0;
    }

    platform::ManualResetEvent paused;

private:
    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    uint32 queued_ = 0;
};

struct Fixture {
    Fixture() noexcept : server(allocator, receiver), event(allocator), peer(allocator) {
    }

    bool Open() noexcept {
        return static_cast<bool>(server.Open("Castle", "Tryout"));
    }

    bool Attach() noexcept {
        return static_cast<bool>(client.Connect(platform::CurrentProcessId(), PatienceMs, peer));
    }

    // 다음 이벤트를 꺼낸다(이미 큐에 있어야 한다).
    bool Take(DebugLinkEventKind kind) noexcept {
        return server.TryTake(event) && event.kind == kind;
    }

    SystemAllocator allocator;
    Receiver receiver;
    DebugLinkServer server;
    DebugLinkEvent event;
    DebugLinkConnection client;
    DebugLinkPeer peer;
};

} // namespace

TEST(SparksDebugLink_CarriesMessagesBothWays) {
    Fixture at;
    REQUIRE(at.Open());
    CHECK(at.server.IsOpen());
    CHECK(at.server.Open("Castle", "Tryout").Error() == ErrorCode::WrongContext);
    Array<uint32> processes(at.allocator);
    REQUIRE(EnumerateDebugProcesses(processes));
    bool listed = false;
    for (const uint32 process : processes) {
        listed = listed || process == platform::CurrentProcessId();
    }

    CHECK(listed);
    REQUIRE(at.Attach());
    CHECK(at.peer.process == platform::CurrentProcessId());
    CHECK(at.peer.version == DebugLinkVersion);
    CHECK(at.peer.project.View() == "Castle" && at.peer.kind.View() == "Tryout" &&
          at.peer.error.IsEmpty());
    REQUIRE(at.receiver.WaitQueued(1));
    REQUIRE(at.Take(DebugLinkEventKind::Connected));
    const uint64 connection = at.event.connection;
    CHECK(connection == 1);

    REQUIRE(at.client.Write("{\"id\":1}"));
    REQUIRE(at.client.Write("")); // 빈 메시지도 메시지다
    REQUIRE(at.receiver.WaitQueued(3));
    CHECK(at.Take(DebugLinkEventKind::Message) && at.event.message.View() == "{\"id\":1}");
    CHECK(at.Take(DebugLinkEventKind::Message) && at.event.message.IsEmpty());
    CHECK(!at.server.TryTake(at.event));

    REQUIRE(at.server.Send(connection, "첫째"));
    REQUIRE(at.server.Send(connection + 1, "다른 연결의 것")); // 버린다
    REQUIRE(at.server.Send(connection, "둘째"));
    String text(at.allocator);
    CHECK(at.client.Read(text).Value() && text.View() == "첫째");
    CHECK(at.client.Read(text).Value() && text.View() == "둘째");

    // 큐에 넣지 않고 받는 스레드에서 처리한다.
    REQUIRE(at.client.Write("pause"));
    CHECK(at.receiver.paused.Wait(PatienceMs) == platform::WaitResult::Signaled);
    CHECK(!at.server.TryTake(at.event));
    at.server.Close();
    CHECK(!at.server.IsOpen());
    CHECK(!at.client.Read(text).Value());
    CHECK(at.client.Write("늦었다").Error() == ErrorCode::Cancelled);
}

// 닫기 직전에 보낸 것까지 도착한다(게임이 끝났다는 알림).
TEST(SparksDebugLink_CloseSendsWhatIsQueued) {
    Fixture at;
    for (uint32 round = 0; round < 8; ++round) {
        REQUIRE(at.Open() && at.Attach() && at.receiver.WaitQueued(1));
        REQUIRE(at.Take(DebugLinkEventKind::Connected));
        constexpr uint32 Count = 64;
        for (uint32 index = 0; index < Count; ++index) {
            REQUIRE(at.server.Send(at.event.connection, "ended"));
        }

        at.server.Close();
        at.receiver.Forget();
        String text(at.allocator);
        for (uint32 index = 0; index < Count; ++index) {
            const auto read = at.client.Read(text);
            REQUIRE(read && read.Value() && text.View() == "ended");
        }

        CHECK(!at.client.Read(text).Value());
        at.client.Close();
    }
}

// 요청의 byte 상한: 큰 요청은 꺼낼 때까지 하나씩만 들어온다. 버리지 않고 순서도 같다.
TEST(SparksDebugLink_LargeRequestsWaitForRoom) {
    Fixture at;
    REQUIRE(at.Open() && at.Attach() && at.receiver.WaitQueued(1));
    REQUIRE(at.Take(DebugLinkEventKind::Connected));
    struct Writer {
        DebugLinkConnection* client;
        bool written = true;
    };
    Writer writer{&at.client};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    Writer& writer = *static_cast<Writer*>(context);
                    SystemAllocator allocator;
                    for (uint32 index = 0; index < 4; ++index) {
                        StringBuilder<> text(allocator);
                        text.AppendFormat("{}", index);
                        while (text.View().ByteCount() < (usize(9) << 20)) {
                            text.Append(
                                "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
                        }

                        writer.written = writer.written && !text.HasFailed() &&
                                         writer.client->Write(text.View());
                    }
                },
                &writer) == platform::ThreadStatus::Success);
    for (uint32 index = 0; index < 4; ++index) {
        REQUIRE(at.receiver.WaitQueued(index + 2));
        REQUIRE(at.Take(DebugLinkEventKind::Message));
        CHECK(at.event.message.View().Data()[0] == static_cast<char>('0' + index));
        // 둘이 함께 상한을 넘으므로 꺼낸 뒤에야 다음 것이 들어온다.
        CHECK(at.event.message.ByteCount() * 2 > DebugLinkServer::MaxQueuedRequestBytes);
    }

    CHECK(thread.Join() == platform::ThreadStatus::Success);
    CHECK(writer.written);
}

// 답을 읽지 않는 상대는 끊는다. 큐가 끝없이 늘지 않는다.
TEST(SparksDebugLink_DisconnectsAPeerThatNeverReads) {
    Fixture at;
    REQUIRE(at.Open() && at.Attach() && at.receiver.WaitQueued(1));
    REQUIRE(at.Take(DebugLinkEventKind::Connected));
    StringBuilder<> block(at.allocator);
    while (block.View().ByteCount() < (usize(8) << 20)) {
        block.Append("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    }

    REQUIRE(!block.HasFailed());
    uint32 sent = 0;
    Result<void> last = Result<void>::Success();
    while (last && sent < 32) {
        last = at.server.Send(at.event.connection, block.View());
        sent += last ? 1u : 0u;
    }

    CHECK(last.Error() == ErrorCode::CapacityExceeded);
    CHECK(sent == 8 || sent == 9); // 쓰기 스레드가 하나를 꺼내 쥐었을 수 있다
    REQUIRE(at.receiver.WaitQueued(2));
    CHECK(at.Take(DebugLinkEventKind::Disconnected));
}

TEST(SparksDebugLink_LargeMessagesArriveWhole) {
    Fixture at;
    REQUIRE(at.Open() && at.Attach() && at.receiver.WaitQueued(1));
    REQUIRE(at.Take(DebugLinkEventKind::Connected));
    StringBuilder<> large(at.allocator);
    for (uint32 index = 0; index < 40'000; ++index) {
        large.AppendFormat("{},", index);
    }

    REQUIRE(!large.HasFailed());
    REQUIRE(at.client.Write(large.View()));
    REQUIRE(at.receiver.WaitQueued(2));
    CHECK(at.Take(DebugLinkEventKind::Message) && at.event.message.View() == large.View());
    REQUIRE(at.server.Send(at.event.connection, large.View()));
    String text(at.allocator);
    CHECK(at.client.Read(text).Value() && text.View() == large.View());
}

TEST(SparksDebugLink_AcceptsAgainAfterADisconnect) {
    Fixture at;
    REQUIRE(at.Open());
    for (uint32 round = 0; round < 3; ++round) {
        REQUIRE(at.Attach());
        REQUIRE(at.receiver.WaitQueued(round * 2 + 1));
        CHECK(at.Take(DebugLinkEventKind::Connected) && at.event.connection == round + 1);
        at.client.Close();
        REQUIRE(at.receiver.WaitQueued(round * 2 + 2));
        CHECK(at.Take(DebugLinkEventKind::Disconnected) && at.event.connection == round + 1);
        CHECK(at.server.Send(round + 1, "받을 상대가 없다"));
    }
}

TEST(SparksDebugLink_RefusesASecondDebugger) {
    Fixture at;
    REQUIRE(at.Open() && at.Attach() && at.receiver.WaitQueued(1));
    DebugLinkConnection second;
    DebugLinkPeer game(at.allocator);
    CHECK(second.Connect(platform::CurrentProcessId(), PatienceMs, game).Error() ==
          ErrorCode::Unsupported);
    CHECK(game.error.View() == "Another debugger is already attached");
    CHECK(game.project.View() == "Castle" && game.kind.View() == "Tryout");
    CHECK(!second.IsOpen());
    // 묻기만 하면 거절한 까닭도 답이다.
    DebugLinkPeer described(at.allocator);
    REQUIRE(DebugLinkConnection::Describe(platform::CurrentProcessId(), PatienceMs, described));
    CHECK(described.error.View() == "Another debugger is already attached");
    CHECK(described.project.View() == "Castle" && described.kind.View() == "Tryout");
    // 먼저 붙은 쪽은 그대로다.
    REQUIRE(at.client.Write("still here"));
    REQUIRE(at.receiver.WaitQueued(2));
    CHECK(at.Take(DebugLinkEventKind::Connected));
    CHECK(at.Take(DebugLinkEventKind::Message) && at.event.message.View() == "still here");
}

// 묻는 연결은 게임 스레드에 보이지 않고, 떠나는 중에 온 디버거를 거절하지 않는다.
TEST(SparksDebugLink_DescribesWithoutAttaching) {
    Fixture at;
    DebugLinkPeer game(at.allocator);
    REQUIRE(at.Open());
    for (uint32 round = 0; round < 50; ++round) {
        REQUIRE(DebugLinkConnection::Describe(platform::CurrentProcessId(), PatienceMs, game));
        CHECK(game.process == platform::CurrentProcessId() && game.version == DebugLinkVersion);
        CHECK(game.project.View() == "Castle" && game.kind.View() == "Tryout" &&
              game.error.IsEmpty());
        REQUIRE(at.Attach());
        REQUIRE(at.receiver.WaitQueued(round * 2 + 1));
        CHECK(at.Take(DebugLinkEventKind::Connected));
        at.client.Close();
        REQUIRE(at.receiver.WaitQueued(round * 2 + 2));
        CHECK(at.Take(DebugLinkEventKind::Disconnected));
        CHECK(!at.server.TryTake(at.event));
    }
}

// 붙고 인사하지 않는 상대가 다음 디버거를 막지 않고, 답하지 않는 게임을 끝없이 기다리지 않는다.
TEST(SparksDebugLink_SilentPeersDoNotBlockOthers) {
    constexpr StringView Prefix = "rocks-sparks";
    Fixture at;
    REQUIRE(at.Open());
    char byte = 0;
    {
        // 다음 상대가 없어도 끊는다.
        platform::LocalConnection alone;
        REQUIRE(alone.Connect(Prefix.Data(), Prefix.ByteCount(), platform::CurrentProcessId(),
                              PatienceMs));
        CHECK(alone.Read(&byte, 1).status.code == platform::FileCode::EndOfFile);
    }

    platform::LocalConnection silent;
    REQUIRE(silent.Connect(Prefix.Data(), Prefix.ByteCount(), platform::CurrentProcessId(),
                           PatienceMs));
    CHECK(at.Attach());
    CHECK(silent.Read(&byte, 1).status.code == platform::FileCode::EndOfFile);
    at.client.Close();
    at.server.Close();

    // 받기만 하고 말하지 않는 게임이다.
    DebugLinkPeer game(at.allocator);
    {
        platform::LocalListener listener;
        REQUIRE(listener.Open(Prefix.Data(), Prefix.ByteCount()));
        CHECK(DebugLinkConnection::Describe(platform::CurrentProcessId(), 50, game).Error() ==
              ErrorCode::Busy);
    }

    platform::LocalListener listener;
    REQUIRE(listener.Open(Prefix.Data(), Prefix.ByteCount()));
    CHECK(at.client.Connect(platform::CurrentProcessId(), 50, game).Error() == ErrorCode::Busy);
    CHECK(!at.client.IsOpen());
}

TEST(SparksDebugLink_RefusesOtherVersionsAndBrokenGreetings) {
    Fixture at;
    REQUIRE(at.Open());
    constexpr StringView Prefix = "rocks-sparks";
    struct Case {
        const char* bytes;
        usize count;
        const char* answer; // 답에 있는 글자(nullptr이면 답 없이 끊는다)
    };
    const Case cases[] = {
        {"\x1b\0\0\0{\"protocol\":99,\"process\":1}", 31, "the debugger speaks 99"},
        // 묻기만 하면 버전이 달라도 누구인지 답한다.
        {"\x28\0\0\0{\"protocol\":99,\"process\":1,\"query\":true}", 44,
         "\"project\":\"Castle\",\"kind\":\"Tryout\"}"},
        {"\x02\0\0\0{}", 6, nullptr},
        {"\x03\0\0\0not", 7, nullptr},
        {"\xff\xff\xff\xff", 4, nullptr}, // 상한을 넘는 길이
        {"\x02\0\0\0\xff\xfe", 6, nullptr},
    };
    for (const Case& entry : cases) {
        platform::LocalConnection raw;
        REQUIRE(raw.Connect(Prefix.Data(), Prefix.ByteCount(), platform::CurrentProcessId(),
                            PatienceMs));
        REQUIRE(raw.Write(entry.bytes, entry.count).status);
        char answer[512];
        usize bytes = 0;
        for (;;) {
            const auto read = raw.Read(answer + bytes, sizeof(answer) - bytes);
            if (!read.status) {
                CHECK(read.status.code == platform::FileCode::EndOfFile);
                break;
            }

            bytes += read.bytes;
        }

        const StringView text(answer, bytes);
        CHECK((bytes != 0) == (entry.answer != nullptr));
        CHECK(entry.answer == nullptr || text.Contains(entry.answer));
    }

    // 잘못된 상대는 게임 스레드에 보이지 않고, 그 뒤에 제대로 된 상대를 받는다.
    CHECK(!at.server.TryTake(at.event));
    CHECK(at.Attach());
}

TEST(SparksDebugLink_DropsLogsInsteadOfGrowing) {
    Fixture at;
    REQUIRE(at.Open() && at.Attach() && at.receiver.WaitQueued(1));
    REQUIRE(at.Take(DebugLinkEventKind::Connected));
    StringBuilder<> block(at.allocator);
    for (uint32 index = 0; index < 64 * 1'024; ++index) {
        block.Append("0123456789abcdef");
    }

    REQUIRE(!block.HasFailed());
    // 상대가 읽지 않는 동안 쓰기 스레드가 하나를 꺼내 쥔다. 그래서 넷이나 다섯이 들어간다.
    uint32 kept = 0;
    for (uint32 index = 0; index < 8; ++index) {
        kept += at.server.SendLog(at.event.connection, block.View()) ? 1u : 0u;
    }

    CHECK(kept == 4 || kept == 5);
    CHECK(at.server.TakeDroppedLogs() == 8 - kept);
    CHECK(at.server.TakeDroppedLogs() == 0);
    // 요청의 답은 로그 상한과 무관하게 들어간다.
    REQUIRE(at.server.Send(at.event.connection, "answer"));
    String text(at.allocator);
    for (uint32 index = 0; index < kept; ++index) {
        CHECK(at.client.Read(text).Value() && text.ByteCount() == block.View().ByteCount());
    }

    CHECK(at.client.Read(text).Value() && text.View() == "answer");

    // 버린 수는 다음 상대에게 넘어가지 않는다.
    for (uint32 index = 0; index < 8; ++index) {
        static_cast<void>(at.server.SendLog(at.event.connection, block.View()));
    }

    at.client.Close();
    REQUIRE(at.receiver.WaitQueued(2));
    REQUIRE(at.Take(DebugLinkEventKind::Disconnected));
    REQUIRE(at.Attach());
    REQUIRE(at.receiver.WaitQueued(3));
    CHECK(at.server.TakeDroppedLogs() == 0);
}

TEST(SparksDebugLink_FullQueueHoldsRequestsBack) {
    Fixture at;
    REQUIRE(at.Open() && at.Attach() && at.receiver.WaitQueued(1));
    constexpr uint32 Count = 3'000;
    struct Writer {
        DebugLinkConnection* client;
        bool written = true;
    };
    Writer writer{&at.client};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    Writer& writer = *static_cast<Writer*>(context);
                    SystemAllocator allocator;
                    for (uint32 index = 0; index < Count; ++index) {
                        StringBuilder<16> text(allocator);
                        text.AppendFormat("{}", index);
                        writer.written = writer.written && writer.client->Write(text.View());
                    }
                },
                &writer) == platform::ThreadStatus::Success);
    REQUIRE(at.receiver.WaitQueued(DebugLinkServer::MaxQueuedEvents));
    CHECK(at.Take(DebugLinkEventKind::Connected));
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(at.receiver.WaitQueued(index + 2));
        StringBuilder<16> expected(at.allocator);
        expected.AppendFormat("{}", index);
        REQUIRE(at.Take(DebugLinkEventKind::Message));
        REQUIRE(at.event.message.View() == expected.View());
    }

    CHECK(thread.Join() == platform::ThreadStatus::Success);
    CHECK(writer.written);
}

TEST(SparksDebugLink_ClosesWithAFullQueueAndASilentPeer) {
    Fixture at;
    REQUIRE(at.Open() && at.Attach() && at.receiver.WaitQueued(1));
    for (uint32 index = 0; index < DebugLinkServer::MaxQueuedEvents + 8; ++index) {
        REQUIRE(at.client.Write("x"));
    }

    REQUIRE(at.receiver.WaitQueued(DebugLinkServer::MaxQueuedEvents));
    at.server.Close();
    CHECK(!at.server.TryTake(at.event));
    // 다시 열 수 있다.
    at.client.Close();
    REQUIRE(at.Open() && at.Attach());
    // 인사하지 않는 상대가 있어도 닫힌다.
    at.client.Close();
    at.server.Close();
    REQUIRE(at.Open());
    platform::LocalConnection silent;
    REQUIRE(silent.Connect("rocks-sparks", 12, platform::CurrentProcessId(), PatienceMs));
    at.server.Close();
    CHECK(at.client.Connect(platform::CurrentProcessId(), 0, at.peer).Error() ==
          ErrorCode::NotFound);
}

} // namespace debug_link_tests_file
#endif
