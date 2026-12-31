#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Launch/EntryPoint.h>
#include <Platform/Atomics.h>
#include <Platform/LocalChannel.h>
#include <Platform/ProcessEntry.h>
#include <Platform/StandardStream.h>
#include <Platform/Thread.h>

// AI 에이전트와 실행 중인 에디터를 잇는 프로그램이다(Docs/Design/EditorAgent). 에이전트가 MCP 서버
// 명령으로 띄우면 표준 입력을 에디터로, 에디터의 답을 표준 출력으로 옮긴다. 내용은 보지 않는다.
//
// 사용 예:
//   RocksAgent                 // 하나뿐인 에디터에 붙는다
//   RocksAgent --process 4242  // 여러 에디터 중 하나를 고른다
//   RocksAgent --process 4242 --chat <토큰>  // 에디터의 대화 창이 띄운 에이전트가 쓴다
//
// 종료 코드: 에이전트가 입력을 닫으면 0, 에디터를 찾지 못하거나 연결이 끊기면 1, 인자가 틀리면 2다.
namespace {

using namespace rocks;

// EditorAgent 플러그인의 AgentChannelPrefix와 같다(플러그인을 링크하지 않는다).
constexpr StringView ChannelPrefix = "rocks-agent";
constexpr StringView ProcessOption = "--process";
constexpr StringView ChatOption = "--chat";
constexpr usize MaxTokenBytes = 128;
constexpr usize MaxEditors = 64;
constexpr uint32 ConnectMilliseconds = 5'000;
constexpr usize CopyBytes = 16 * 1024;

constexpr int ExitFinished = 0;
constexpr int ExitNoEditor = 1;
constexpr int ExitBadArguments = 2;

void Report(StringView line) noexcept {
    static_cast<void>(platform::WriteStandardStream(platform::StandardStream::Error, line.Data(),
                                                    line.ByteCount()));
}

// 에디터의 답을 표준 출력으로 옮기는 쪽이다. 에디터가 끊으면 프로세스를 끝낸다: 표준 입력을 읽는
// 쪽은 에이전트가 무언가 쓸 때까지 깨지 않고, 에이전트는 프로세스가 끝나야 끊긴 것을 안다.
struct AnswerCopy {
    platform::LocalConnection connection;
    platform::Atomic<uint32> finishing{0};

    static void Run(void* context) noexcept {
        auto& copy = *static_cast<AnswerCopy*>(context);
        char buffer[CopyBytes];
        for (;;) {
            const platform::FileTransfer read = copy.connection.Read(buffer, sizeof(buffer));
            if (!read.status ||
                !platform::WriteStandardStream(platform::StandardStream::Output, buffer, read.bytes)
                     .status) {
                break;
            }
        }

        if (copy.finishing.Load<platform::MemoryOrder::Acquire>() == 0) {
            Report("RocksAgent: the editor closed the connection\n");
            platform::ExitProcessWithoutTeardown(ExitNoEditor);
        }
    }
};

// 붙을 에디터를 고른다. 고르지 못하면 까닭을 쓰고 거짓이다.
bool FindEditor(Allocator& allocator, uint32& process) noexcept {
    uint32 processes[MaxEditors];
    usize count = 0;
    static_cast<void>(platform::EnumerateLocalChannels(
        ChannelPrefix.Data(), ChannelPrefix.ByteCount(), processes, MaxEditors, count));
    if (count == 1) {
        process = processes[0];
        return true;
    }

    if (count == 0) {
        Report("RocksAgent: no running Rocks Strata editor accepts agents. Open the project in the "
               "editor and check that the EditorAgent plugin is enabled\n");
        return false;
    }

    StringBuilder<512> message(allocator);
    message.Append("RocksAgent: several editors are running. Choose one with --process:");
    for (usize index = 0; index < count && index < MaxEditors; ++index) {
        message.AppendFormat(" {}", processes[index]);
    }

    message.Append("\n");
    Report(message.View());
    return false;
}

// 토큰은 에디터가 만든 글자와 숫자다. JSON에 그대로 넣으므로 다른 글자는 받지 않는다.
bool IsToken(StringView token) noexcept {
    for (const char character : token) {
        const bool letter = (character >= 'a' && character <= 'z') ||
                            (character >= 'A' && character <= 'Z') ||
                            (character >= '0' && character <= '9');
        if (!letter) {
            return false;
        }
    }

    return !token.IsEmpty() && token.ByteCount() <= MaxTokenBytes;
}

// 이 연결이 어느 대화의 것인지 첫 줄로 알린다.
bool TellChat(Allocator& allocator, platform::LocalConnection& connection,
              StringView token) noexcept {
    StringBuilder<256> line(allocator);
    line.Append(R"({"jsonrpc":"2.0","method":"rocks/chat","params":{"token":")");
    line.Append(token).Append("\"}}\n");
    return line.Status() &&
           connection.Write(line.View().Data(), line.View().ByteCount()).status;
}

int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint32 process = 0;
    StringView token;
    if (arguments.Size() == 4 && arguments[2] == ChatOption) {
        token = arguments[3];
        if (!IsToken(token)) {
            Report("RocksAgent: --chat needs a token from the editor\n");
            return ExitBadArguments;
        }
    }

    const usize expected = token.IsEmpty() ? 2 : 4;
    if (arguments.Size() == expected && arguments[0] == ProcessOption) {
        const auto parsed = TryParseUInt32(arguments[1]);
        if (!parsed) {
            Report("RocksAgent: --process needs a process ID\n");
            return ExitBadArguments;
        }

        process = parsed.Value();
    } else if (!arguments.IsEmpty()) {
        Report("Usage: RocksAgent [--process <id> [--chat <token>]]\n");
        return ExitBadArguments;
    } else if (!FindEditor(context.DefaultAllocator(), process)) {
        return ExitNoEditor;
    }

    AnswerCopy answers;
    if (!answers.connection.Connect(ChannelPrefix.Data(), ChannelPrefix.ByteCount(), process,
                                    ConnectMilliseconds)) {
        Report("RocksAgent: the editor did not accept the connection\n");
        return ExitNoEditor;
    }

    if (!token.IsEmpty() && !TellChat(context.DefaultAllocator(), answers.connection, token)) {
        Report("RocksAgent: the editor closed the connection\n");
        return ExitNoEditor;
    }

    platform::Thread thread;
    platform::ThreadOptions options;
    options.name = "AgentAnswers";
    if (thread.Start(&AnswerCopy::Run, &answers, options) != platform::ThreadStatus::Success) {
        Report("RocksAgent: the answer thread could not start\n");
        return ExitNoEditor;
    }

    char buffer[CopyBytes];
    for (;;) {
        const platform::FileTransfer read = platform::ReadStandardInput(buffer, sizeof(buffer));
        if (!read.status || !answers.connection.Write(buffer, read.bytes).status) {
            break;
        }
    }

    answers.finishing.Store<platform::MemoryOrder::Release>(1);
    answers.connection.Shutdown();
    static_cast<void>(thread.Join());
    return ExitFinished;
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "RocksAgent", .kind = launch::ApplicationKind::Tool, .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
