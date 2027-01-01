#include <Core/AtomicFileWrite.h>
#include <Core/Move.h>
#include <Launch/EntryPoint.h>
#include <NetBase/NetMemory.h>
#include <NetBotTool/NetBotArguments.h>
#include <NetBotTool/NetBotReport.h>
#include <NetSocket/NetResolver.h>
#include <Platform/Clock.h>
#include <Platform/OpenFileLimit.h>
#include <Platform/StandardStream.h>
#include <Platform/Thread.h>

// 돌고 있는 서버에 봇들을 붙여 부하를 거는 도구다(Docs/Design/GameNetworking 7.58절). 표준 출력에는
// 상태가 바뀔 때와 1초마다 JSON 한 줄을, --report에는 마지막 보고를 쓴다. 인자는 NetBotUsage에
// 있다.
//
// 종료 코드: 0 정상, 1 붙지 못했거나 Travel 밖의 까닭으로 끊긴 봇이 있음, 2 인자.
namespace {

using namespace rocks;
using namespace rocks::net;

constexpr int ExitFailed = 1;
constexpr int ExitUsage = 2;
constexpr uint32 UpdateMs = 10;
constexpr uint64 InputCheckNs = 250'000'000;
constexpr usize InputChunkBytes = 64 * 1024;
// Posix에서 봇의 소켓 하나가 여는 수와, 프로그램이 따로 쓰는 수다.
constexpr uint32 FilesPerBot = 3;
constexpr uint32 OtherFiles = 64;

void Write(platform::StandardStream stream, StringView text) noexcept {
    (void)platform::WriteStandardStream(stream, text.Data(), text.ByteCount());
}

template <class... Args>
void Complain(StringView format, const Args&... args) noexcept {
    StringBuilder<> text(NetAllocator());
    (void)text.TryAppend("NetBot: ");
    (void)text.TryAppendFormat(format, args...);
    (void)text.TryAppend("\n");
    Write(platform::StandardStream::Error, text.View());
}

// 봇을 띄운 쪽이 표준 입력을 닫았는지다. 온 글은 버린다.
class InputWatch {
public:
    bool HasEnded(uint64 nowNs) noexcept {
        if (nowNs - checkedNs_ < InputCheckNs) {
            return false;
        }

        checkedNs_ = nowNs;
        const platform::FileTransfer read =
            platform::ReadStandardInput(buffer_, sizeof(buffer_), 0);
        return read.status.code == platform::FileCode::EndOfFile;
    }

private:
    uint64 checkedNs_ = 0;
    uint8 buffer_[InputChunkBytes];
};

Result<void> TryDescribe(const NetBotArguments& arguments, NetBotRunDesc& desc) noexcept {
    auto resolved =
        TryResolveNetTarget(arguments.host, NetDefaultGamePort, Span<NetAddress>(desc.addresses));
    if (!resolved) {
        Complain("{} could not be resolved: {}", arguments.host, ErrorCodeName(resolved.Error()));
        return Result<void>::Failure(resolved.Error());
    }

    desc.addressCount = static_cast<uint32>(resolved.Value());
    desc.hasKey = arguments.hasKey;
    for (usize index = 0; index < crypto::ChannelKeyBytes; ++index) {
        desc.key[index] = arguments.key[index];
    }

    desc.durationMs = arguments.durationSeconds * 1'000;
    desc.files = &platform::PhysicalFileSystem();
    desc.crowd.count = arguments.count;
    desc.crowd.threads = arguments.threads;
    desc.crowd.joinRate = arguments.joinRate;
    desc.crowd.seed = arguments.seed;
    desc.crowd.levels = arguments.levels;
    desc.crowd.conditions = NetSimulationPresetConditions(arguments.simulation);
    if (!desc.password.TryAssign(arguments.password) ||
        !desc.levelsPath.TryAssign(arguments.levelsPath) ||
        !desc.crowd.namePrefix.TryAssign(arguments.name)) {
        Complain("The arguments could not be kept: {}", ErrorCodeName(ErrorCode::OutOfMemory));
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (arguments.tokenPath.IsEmpty()) {
        return Result<void>::Success();
    }

    auto read =
        ReadNetBotTokens(*desc.files, arguments.tokenPath, arguments.count, desc.crowd.tokens);
    if (!read) {
        Complain("{} does not give {} tokens: {}", arguments.tokenPath, arguments.count,
                 ErrorCodeName(read.Error()));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

void WriteStatus(const NetBotRun& run) noexcept {
    StringBuilder<> line(NetAllocator());
    if (WriteNetBotStatus(run, line)) {
        Write(platform::StandardStream::Output, line.View());
    }
}

Result<void> TryWriteReport(const NetBotRun& run, StringView path) noexcept {
    StringBuilder<> text(NetAllocator());
    if (auto written = WriteNetBotReport(run, text); !written) {
        return written;
    }

    const StringView report = text.View();
    auto stored = WriteFileAtomically(
        platform::PhysicalFileSystem(), NetAllocator(), path,
        Span<const uint8>(reinterpret_cast<const uint8*>(report.Data()), report.ByteCount()));
    return stored ? Result<void>::Success() : Result<void>::Failure(stored.Error());
}

bool WriteReport(const NetBotRun& run, StringView path) noexcept {
    auto written = TryWriteReport(run, path);
    if (!written) {
        Complain("The report could not be written to {}: {}", path, ErrorCodeName(written.Error()));
    }

    return written.IsOk();
}

int RunMain(launch::ApplicationContext& context) noexcept {
    StringView rejected;
    auto parsed = ParseNetBotArguments(context.Arguments(), rejected);
    if (!parsed) {
        Complain("{} is {}", rejected,
                 parsed.Error() == ErrorCode::Unsupported
                     ? StringView("not in this build")
                     : StringView("missing, wrong or given twice"));
        Write(platform::StandardStream::Error, NetBotUsage());
        return ExitUsage;
    }

    const NetBotArguments& arguments = parsed.Value();
    if (arguments.exitsOnInputEnd && !platform::IsStandardInputPipe()) {
        // 파일과 null 장치는 바로 끝이라 뜨자마자 끝난다.
        Complain("--exit-on-input-end needs a pipe as the standard input");
        return ExitUsage;
    }

    if (!platform::RaiseOpenFileLimit(uint64{arguments.count} * FilesPerBot + OtherFiles)) {
        Complain("{} bots need {} open files and this process may not open that many",
                 arguments.count, uint64{arguments.count} * FilesPerBot + OtherFiles);
        return ExitFailed;
    }

    NetBotRunDesc desc;
    if (auto described = TryDescribe(arguments, desc); !described) {
        return described.Error() == ErrorCode::InvalidArgument ? ExitUsage : ExitFailed;
    }

    static NetBotRun run; // 히스토그램이 커서 스택에 두지 않는다
    if (auto started = run.TryStart(Move(desc), platform::MonotonicNanoseconds()); !started) {
        Complain("The server cannot be asked: {}", ErrorCodeName(started.Error()));
        return ExitFailed;
    }

    static InputWatch input;
    NetBotStatusWatch watch;
    while (run.Stage() != NetBotRunStage::Done) {
        const uint64 nowNs = platform::MonotonicNanoseconds();
        if (launch::IsTerminationRequested() ||
            (arguments.exitsOnInputEnd && input.HasEnded(nowNs))) {
            run.Leave();
        }

        run.Update(nowNs);
        if (watch.IsDue(run, nowNs)) {
            WriteStatus(run);
        }

        platform::SleepFor(UpdateMs);
    }

    if (!run.Failure().IsEmpty()) {
        Complain("{}", run.Failure());
    }

    const bool isReported =
        arguments.reportPath.IsEmpty() || WriteReport(run, arguments.reportPath);
    return run.HasFailed() || !isReported ? ExitFailed : 0;
}

// 사람이 없는 기계에서도 돈다. Ctrl-C와 SIGTERM을 받으면 서버에 알리고 나간다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "NetBot",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true, .handleTerminationRequests = true},
        .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
