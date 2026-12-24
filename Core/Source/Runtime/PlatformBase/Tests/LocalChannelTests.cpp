#include <Platform/File.h>
#include <Platform/LocalChannel.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>

#if ROCKS_PLATFORM_WINDOWS
#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <AclAPI.h>

#include <Platform/Win64/WindowsHeadersEnd.h>
#elif ROCKS_PLATFORM_MAC
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace rocks;
namespace local_channel_tests_file {

using namespace rocks::platform;
using namespace rocks::test;

// 로컬 채널 계약(Platform/LocalChannel.h)을 실제 OS 채널로 검사한다. 순서는 sleep이 아니라 event와
// 스레드 회수로 만든다. 접두는 시험마다 다르게 둔다(시험 실행 파일 여럿이 함께 돌아도 프로세스 ID가
// 이름에 들어가 겹치지 않는다).
namespace {

// 스레드 하나로 function을 돌리고 소멸할 때 회수한다.
template <typename Function>
class ScopedThread {
public:
    explicit ScopedThread(Function& function) noexcept {
        started_ =
            thread_.Start([](void* context) noexcept { (*static_cast<Function*>(context))(); },
                          &function) == ThreadStatus::Success;
    }

    ~ScopedThread() noexcept {
        Join();
    }

    bool Started() const noexcept {
        return started_;
    }

    void Join() noexcept {
        if (thread_.IsJoinable()) {
            static_cast<void>(thread_.Join());
        }
    }

private:
    Thread thread_;
    bool started_ = false;
};

// 이 플랫폼이 채널을 지원하지 않으면 Unsupported인지 확인하고 시험을 건너뛴다.
bool SkipUnsupported() noexcept {
    if (ProcessSpawnExpected()) {
        return false;
    }

    LocalListener listener;
    CHECK(listener.Open("rocks-test", 10).code == FileCode::Unsupported);
    LocalConnection connection;
    CHECK(connection.Connect("rocks-test", 10, 1, 0).code == FileCode::Unsupported);
    usize count = 7;
    CHECK(EnumerateLocalChannels("rocks-test", 10, nullptr, 0, count).code ==
          FileCode::Unsupported);
    CHECK(count == 0);
    return true;
}

// 한 프로세스 안에서 이어진 두 끝이다. 붙는 쪽이 Accept를 기다리지 않으므로 스레드가 필요 없다.
struct Pair {
    LocalListener listener;
    LocalConnection server;
    LocalConnection client;

    bool Open(const char* prefix) noexcept {
        const usize bytes = strlen(prefix);
        return listener.Open(prefix, bytes) &&
               client.Connect(prefix, bytes, CurrentProcessId(), 30'000) && listener.Accept(server);
    }
};

bool ReadExact(LocalConnection& connection, void* buffer, usize bytes) noexcept {
    usize done = 0;
    while (done < bytes) {
        const FileTransfer read = connection.Read(static_cast<uint8*>(buffer) + done, bytes - done);
        if (!read.status || read.bytes == 0) {
            return false;
        }

        done += read.bytes;
    }

    return true;
}

bool Contains(const uint32* values, usize count, uint32 value) noexcept {
    for (usize i = 0; i < count; ++i) {
        if (values[i] == value) {
            return true;
        }
    }

    return false;
}

bool IsListed(const char* prefix, uint32 processId) noexcept {
    uint32 processes[256];
    usize count = 0;
    return EnumerateLocalChannels(prefix, strlen(prefix), processes, 256, count) &&
           Contains(processes, count, processId);
}

uint8 PatternByte(usize index) noexcept {
    return static_cast<uint8>((index * 31u + (index >> 13)) & 0xFFu);
}

} // namespace

TEST(LocalChannel_RoundTripsBothWays) {
    if (SkipUnsupported()) {
        return;
    }

    Pair pair;
    REQUIRE(pair.Open("rocks-test-round"));

    const FileTransfer asked = pair.client.Write("ping", 4);
    CHECK(asked.status);
    CHECK(asked.bytes == 4);
    char text[4]{};
    REQUIRE(ReadExact(pair.server, text, 4));
    CHECK(memcmp(text, "ping", 4) == 0);

    REQUIRE(pair.server.Write("pong", 4).status);
    REQUIRE(ReadExact(pair.client, text, 4));
    CHECK(memcmp(text, "pong", 4) == 0);

    // 빈 쓰기는 아무것도 보내지 않고, 다음 데이터만 도착한다.
    const FileTransfer empty = pair.client.Write(nullptr, 0);
    CHECK(empty.status);
    CHECK(empty.bytes == 0);
    REQUIRE(pair.client.Write("x", 1).status);
    const FileTransfer read = pair.server.Read(text, sizeof(text));
    CHECK(read.status);
    CHECK(read.bytes == 1);
    CHECK(text[0] == 'x');
}

TEST(LocalChannel_LargeMessagesCrossInBothDirectionsAtOnce) {
    if (SkipUnsupported()) {
        return;
    }

    constexpr usize Bytes = 5u * 1024u * 1024u + 123u;
    Pair pair;
    REQUIRE(pair.Open("rocks-test-large"));
    auto* sent = static_cast<uint8*>(AlignedAllocate(Bytes, 16));
    auto* atServer = static_cast<uint8*>(AlignedAllocate(Bytes, 16));
    auto* atClient = static_cast<uint8*>(AlignedAllocate(Bytes, 16));
    REQUIRE(sent != nullptr && atServer != nullptr && atClient != nullptr);
    for (usize i = 0; i < Bytes; ++i) {
        sent[i] = PatternByte(i);
    }

    // 양쪽이 OS 버퍼보다 큰 데이터를 함께 쓴다. 한 연결의 Read와 Write가 서로를 막으면 끝나지
    // 않는다.
    bool clientWrote = false;
    bool serverWrote = false;
    bool serverRead = false;
    auto writeClient = [&]() noexcept {
        const FileTransfer written = pair.client.Write(sent, Bytes);
        clientWrote = written.status && written.bytes == Bytes;
    };
    auto writeServer = [&]() noexcept {
        const FileTransfer written = pair.server.Write(sent, Bytes);
        serverWrote = written.status && written.bytes == Bytes;
    };
    auto readServer = [&]() noexcept { serverRead = ReadExact(pair.server, atServer, Bytes); };
    {
        ScopedThread clientWriter(writeClient);
        ScopedThread serverWriter(writeServer);
        ScopedThread serverReader(readServer);
        CHECK(clientWriter.Started() && serverWriter.Started() && serverReader.Started());
        CHECK(ReadExact(pair.client, atClient, Bytes));
    }

    CHECK(clientWrote);
    CHECK(serverWrote);
    CHECK(serverRead);
    CHECK(memcmp(sent, atServer, Bytes) == 0);
    CHECK(memcmp(sent, atClient, Bytes) == 0);
    AlignedFree(sent);
    AlignedFree(atServer);
    AlignedFree(atClient);
}

TEST(LocalChannel_PeerCloseDeliversWrittenDataThenEndOfFile) {
    if (SkipUnsupported()) {
        return;
    }

    Pair pair;
    REQUIRE(pair.Open("rocks-test-close"));
    REQUIRE(pair.client.Write("last", 4).status);
    pair.client.Close();
    CHECK(!pair.client.IsOpen());

    char text[4]{};
    REQUIRE(ReadExact(pair.server, text, 4));
    CHECK(memcmp(text, "last", 4) == 0);
    for (int i = 0; i < 2; ++i) {
        const FileTransfer read = pair.server.Read(text, sizeof(text));
        CHECK(read.status.code == FileCode::EndOfFile);
        CHECK(read.bytes == 0);
    }

    CHECK(pair.server.Write("late", 4).status.code == FileCode::EndOfFile);
}

TEST(LocalChannel_PeerClosedBeforeAcceptIsStillDelivered) {
    if (SkipUnsupported()) {
        return;
    }

    constexpr char Prefix[] = "rocks-test-early";
    LocalListener listener;
    REQUIRE(listener.Open(Prefix, sizeof(Prefix) - 1));
    LocalConnection client;
    REQUIRE(client.Connect(Prefix, sizeof(Prefix) - 1, CurrentProcessId(), 30'000));
    REQUIRE(client.Write("early", 5).status);
    client.Close();

    LocalConnection server;
    REQUIRE(listener.Accept(server));
    char text[5]{};
    REQUIRE(ReadExact(server, text, 5));
    CHECK(memcmp(text, "early", 5) == 0);
    CHECK(server.Read(text, sizeof(text)).status.code == FileCode::EndOfFile);
}

TEST(LocalChannel_ShutdownWakesReadWriteAndAccept) {
    if (SkipUnsupported()) {
        return;
    }

    // 신호 뒤 Shutdown이 먼저 닿든 막힌 뒤에 닿든 결과는 같아야 한다(NotOpen).
    {
        Pair pair;
        REQUIRE(pair.Open("rocks-test-wake-read"));
        ManualResetEvent entered;
        FileTransfer read;
        auto body = [&]() noexcept {
            char byte = 0;
            entered.Signal();
            read = pair.server.Read(&byte, 1);
        };
        ScopedThread thread(body);
        REQUIRE(thread.Started());
        entered.Wait();
        pair.server.Shutdown();
        thread.Join();
        CHECK(read.status.code == FileCode::NotOpen);
        CHECK(read.bytes == 0);
        char byte = 0;
        CHECK(pair.server.Read(&byte, 1).status.code == FileCode::NotOpen);
        CHECK(pair.server.Write(&byte, 1).status.code == FileCode::NotOpen);
        CHECK(pair.server.IsOpen());
        pair.server.Shutdown();
    }

    {
        // 상대가 읽지 않으므로 끝까지 쓸 수 없는 쓰기다.
        Pair pair;
        REQUIRE(pair.Open("rocks-test-wake-write"));
        constexpr usize Bytes = 8u * 1024u * 1024u;
        void* data = AlignedAllocate(Bytes, 16);
        REQUIRE(data != nullptr);
        MemorySet(data, 0x5A, Bytes);
        ManualResetEvent entered;
        FileTransfer written;
        auto body = [&]() noexcept {
            entered.Signal();
            written = pair.server.Write(data, Bytes);
        };
        ScopedThread thread(body);
        REQUIRE(thread.Started());
        entered.Wait();
        pair.server.Shutdown();
        thread.Join();
        CHECK(written.status.code == FileCode::NotOpen);
        CHECK(written.bytes < Bytes);
        AlignedFree(data);
    }

    {
        constexpr char Prefix[] = "rocks-test-wake-accept";
        LocalListener listener;
        REQUIRE(listener.Open(Prefix, sizeof(Prefix) - 1));
        ManualResetEvent entered;
        FileStatus accepted;
        LocalConnection connection;
        auto body = [&]() noexcept {
            entered.Signal();
            accepted = listener.Accept(connection);
        };
        ScopedThread thread(body);
        REQUIRE(thread.Started());
        entered.Wait();
        listener.Shutdown();
        thread.Join();
        CHECK(accepted.code == FileCode::NotOpen);
        CHECK(!connection.IsOpen());
        CHECK(listener.Accept(connection).code == FileCode::NotOpen);
        listener.Shutdown();
        listener.Close();
        // 닫은 뒤에는 같은 이름으로 다시 열 수 있다.
        CHECK(listener.Open(Prefix, sizeof(Prefix) - 1));
    }
}

TEST(LocalChannel_AcceptsConnectionsOneAfterAnother) {
    if (SkipUnsupported()) {
        return;
    }

    constexpr char Prefix[] = "rocks-test-many";
    LocalListener listener;
    REQUIRE(listener.Open(Prefix, sizeof(Prefix) - 1));
    LocalConnection servers[4];
    LocalConnection clients[4];
    for (uint8 i = 0; i < 4; ++i) {
        REQUIRE(clients[i].Connect(Prefix, sizeof(Prefix) - 1, CurrentProcessId(), 30'000));
        REQUIRE(listener.Accept(servers[i]));
        REQUIRE(clients[i].Write(&i, 1).status);
    }

    for (uint8 i = 0; i < 4; ++i) {
        uint8 value = 0xFF;
        REQUIRE(ReadExact(servers[i], &value, 1));
        CHECK(value == i);
    }

    // 받은 연결은 채널을 닫아도 남는다.
    listener.Close();
    REQUIRE(servers[3].Write("z", 1).status);
    char byte = 0;
    REQUIRE(ReadExact(clients[3], &byte, 1));
    CHECK(byte == 'z');
}

TEST(LocalChannel_ReportsMisuseAndMissingChannels) {
    if (SkipUnsupported()) {
        return;
    }

    constexpr char Prefix[] = "rocks-test-misuse";
    constexpr usize PrefixBytes = sizeof(Prefix) - 1;
    const uint32 self = CurrentProcessId();
    LocalListener listener;
    LocalConnection connection;
    const char tooLong[] = "abcdefghijklmnopqrstuvwxyz0123456";
    static_assert(sizeof(tooLong) - 1 == MaxLocalChannelPrefixBytes + 1);
    struct {
        const char* text;
        usize bytes;
    } const refused[] = {{nullptr, 3},
                         {"", 0},
                         {"a/b", 3},
                         {"a\\b", 3},
                         {"a b", 3},
                         {"..", 2},
                         {"a\0b", 3},
                         {"\xEA\xB0\x80", 3},
                         {tooLong, sizeof(tooLong) - 1}};
    for (const auto& prefix : refused) {
        usize count = 3;
        CHECK(listener.Open(prefix.text, prefix.bytes).code == FileCode::InvalidArgument);
        CHECK(connection.Connect(prefix.text, prefix.bytes, self, 0).code ==
              FileCode::InvalidArgument);
        CHECK(EnumerateLocalChannels(prefix.text, prefix.bytes, nullptr, 0, count).code ==
              FileCode::InvalidArgument);
        CHECK(count == 0);
    }

    CHECK(connection.Connect(Prefix, PrefixBytes, 0, 0).code == FileCode::InvalidArgument);
    CHECK(connection.Connect(Prefix, PrefixBytes, self, 0).code == FileCode::NotFound);
    CHECK(!connection.IsOpen());

    char byte = 0;
    CHECK(connection.Read(&byte, 1).status.code == FileCode::NotOpen);
    CHECK(connection.Write(&byte, 1).status.code == FileCode::NotOpen);
    CHECK(listener.Accept(connection).code == FileCode::NotOpen);
    connection.Shutdown();
    connection.Close();
    listener.Shutdown();
    listener.Close();

    Pair pair;
    REQUIRE(pair.Open(Prefix));
    CHECK(pair.listener.Open(Prefix, PrefixBytes).code == FileCode::AlreadyOpen);
    CHECK(listener.Open(Prefix, PrefixBytes).code == FileCode::AlreadyExists);
    CHECK(!listener.IsOpen());
    CHECK(pair.client.Connect(Prefix, PrefixBytes, self, 0).code == FileCode::AlreadyOpen);
    CHECK(pair.listener.Accept(pair.server).code == FileCode::AlreadyOpen);
    CHECK(pair.client.Read(nullptr, 1).status.code == FileCode::InvalidArgument);
    CHECK(pair.client.Read(&byte, 0).status.code == FileCode::InvalidArgument);
    CHECK(pair.client.Write(nullptr, 1).status.code == FileCode::InvalidArgument);

    // 이동하면 연결이 옮겨 간다.
    LocalConnection moved = static_cast<LocalConnection&&>(pair.client);
    CHECK(!pair.client.IsOpen());
    REQUIRE(moved.Write("m", 1).status);
    REQUIRE(ReadExact(pair.server, &byte, 1));
    CHECK(byte == 'm');
}

TEST(LocalChannel_EnumerationFindsOnlyThePrefix) {
    if (SkipUnsupported()) {
        return;
    }

    const uint32 self = CurrentProcessId();
    CHECK(!IsListed("rocks-test-list", self));
    LocalListener listener;
    REQUIRE(listener.Open("rocks-test-list-more", 20));
    // 다른 접두의 앞부분이 같아도 섞이지 않는다.
    CHECK(!IsListed("rocks-test-list", self));
    CHECK(IsListed("rocks-test-list-more", self));

    usize count = 0;
    CHECK(EnumerateLocalChannels("rocks-test-list-more", 20, nullptr, 0, count).code ==
          FileCode::Overflow);
    CHECK(count >= 1);
    CHECK(EnumerateLocalChannels("rocks-test-list-more", 20, nullptr, 1, count).code ==
          FileCode::InvalidArgument);

    listener.Close();
    CHECK(!IsListed("rocks-test-list-more", self));
}

TEST(LocalChannel_AnotherProcessServesAndItsNameGoesAwayWithIt) {
    if (SkipUnsupported()) {
        return;
    }

    constexpr char Prefix[] = "rocks-test-probe";
    char path[4096]{};
    usize pathBytes = 0;
    REQUIRE(GetExecutablePath(path, sizeof(path), pathBytes));
    const ProcessArgument arguments[] = {
        {"--process-probe", 15}, {"channel-echo", 12}, {Prefix, sizeof(Prefix) - 1}};
    ProcessStartInfo info;
    info.executable = path;
    info.executableBytes = pathBytes;
    info.arguments = arguments;
    info.argumentCount = 3;
    info.output = ProcessStreamMode::Pipe;
    info.error = ProcessStreamMode::Null;
    Process child;
    REQUIRE(child.Start(info));

    // 자식은 채널을 연 뒤 "ready\n"을 쓴다.
    char ready[6]{};
    usize got = 0;
    while (got < sizeof(ready)) {
        const FileTransfer read =
            child.Read(ProcessStream::Output, ready + got, sizeof(ready) - got);
        REQUIRE(read.status);
        got += read.bytes;
    }

    REQUIRE(memcmp(ready, "ready\n", 6) == 0);
    CHECK(IsListed(Prefix, child.Id()));

    LocalConnection connection;
    REQUIRE(connection.Connect(Prefix, sizeof(Prefix) - 1, child.Id(), 30'000));
    REQUIRE(connection.Write("across", 6).status);
    char text[6]{};
    REQUIRE(ReadExact(connection, text, 6));
    CHECK(memcmp(text, "across", 6) == 0);

    // 정리하지 못하고 죽은 프로세스의 채널이다: 연결은 끝나고, 이름은 목록에서 빠지고, 붙을 수
    // 없다.
    const uint32 childId = child.Id();
    REQUIRE(child.Terminate());
    REQUIRE(child.Wait() == WaitResult::Signaled);
    CHECK(connection.Read(text, sizeof(text)).status.code == FileCode::EndOfFile);
    connection.Close();
    child.Close();
    CHECK(!IsListed(Prefix, childId));
    CHECK(connection.Connect(Prefix, sizeof(Prefix) - 1, childId, 0).code == FileCode::NotFound);
}

#if ROCKS_PLATFORM_WINDOWS
TEST(LocalChannel_OnlyTheCurrentUserIsAllowed) {
    constexpr char Prefix[] = "rocks-test-secure";
    LocalListener listener;
    REQUIRE(listener.Open(Prefix, sizeof(Prefix) - 1));

    wchar_t path[96]{};
    swprintf_s(path, L"\\\\.\\pipe\\rocks-test-secure-%u", CurrentProcessId());
    HANDLE pipe =
        CreateFileW(path, READ_CONTROL | GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    REQUIRE(pipe != INVALID_HANDLE_VALUE);
    PSID owner = nullptr;
    PACL list = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const DWORD error = GetSecurityInfo(pipe, SE_KERNEL_OBJECT,
                                        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                        &owner, nullptr, &list, nullptr, &descriptor);
    CloseHandle(pipe);
    REQUIRE(error == ERROR_SUCCESS);

    alignas(TOKEN_USER) uint8 storage[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    HANDLE token = nullptr;
    REQUIRE(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token));
    DWORD written = 0;
    const BOOL read = GetTokenInformation(token, TokenUser, storage, sizeof(storage), &written);
    CloseHandle(token);
    REQUIRE(read);
    PSID user = reinterpret_cast<TOKEN_USER*>(storage)->User.Sid;

    // DACL이 없으면(null) 모두 허용이라는 뜻이므로 항목 하나가 있어야 한다.
    CHECK(EqualSid(owner, user));
    REQUIRE(list != nullptr);
    CHECK(list->AceCount == 1);
    void* entry = nullptr;
    REQUIRE(GetAce(list, 0, &entry));
    const auto* allowed = static_cast<const ACCESS_ALLOWED_ACE*>(entry);
    CHECK(allowed->Header.AceType == ACCESS_ALLOWED_ACE_TYPE);
    CHECK(EqualSid(const_cast<DWORD*>(&allowed->SidStart), user));
    LocalFree(descriptor);
}
#elif ROCKS_PLATFORM_MAC
TEST(LocalChannel_OnlyTheCurrentUserIsAllowed) {
    LocalListener listener;
    REQUIRE(listener.Open("rocks-test-secure", 17));
    char folder[64]{};
    snprintf(folder, sizeof(folder), "/tmp/rocks-%u", static_cast<unsigned>(geteuid()));
    struct stat info{};
    REQUIRE(lstat(folder, &info) == 0);
    CHECK(S_ISDIR(info.st_mode));
    CHECK(info.st_uid == geteuid());
    CHECK((info.st_mode & 0777) == 0700);
}
#endif

} // namespace local_channel_tests_file
