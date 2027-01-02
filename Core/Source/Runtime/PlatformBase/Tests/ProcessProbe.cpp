#include <Base/Compiler.h>
#include <Platform/Clock.h>
#include <Platform/DynamicLibrary.h>
#include <Platform/File.h>
#include <Platform/LocalChannel.h>
#include <Platform/Memory.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <Platform/StandardStream.h>
#include <Platform/Thread.h>
#include <TestSupport/DynamicLibraryFixture.h>
#include <TestSupport/ProcessProbe.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace rocks;
using namespace rocks::platform;

// Process 시험의 자식 쪽이다. 테스트 실행 파일을 "--process-probe <모드> ..."로 다시 띄우면
// Programs/FoundationTests/Private/Main.cpp가 시험을 돌리지 않고 이 함수로 온다.
namespace rocks::test {

namespace {

bool Equal(const char* left, const char* right) noexcept {
    return strcmp(left, right) == 0;
}

bool WriteText(int stream, const char* text) noexcept {
    return WriteStandardStream(stream, text, strlen(text));
}

int EchoArguments(int argc, const char* const* argv) noexcept {
    static char storage[64 * 1024];
    const char* arguments[64];
    const usize count = ReadUtf8Arguments(argc, argv, storage, sizeof(storage), arguments, 64);
    if (count < 3) {
        return 92;
    }

    for (usize i = 3; i < count; ++i) {
        char length[32];
        const usize bytes = strlen(arguments[i]);
        snprintf(length, sizeof(length), "%llu:", static_cast<unsigned long long>(bytes));
        if (!WriteText(1, length) || !WriteStandardStream(1, arguments[i], bytes) ||
            !WriteText(1, ";")) {
            return 93;
        }
    }

    return 0;
}

// PlatformBase 표준 스트림 API(Platform/StandardStream.h)로 입력을 출력에 그대로 옮기고, 끝나면
// 오류 스트림에 "done"을 쓴다(SparksTools T2 — SE-B7 시험).
int PlatformCat() noexcept {
    static char chunk[16 * 1024];
    for (;;) {
        const FileTransfer read = platform::ReadStandardInput(chunk, sizeof(chunk));
        if (read.status.code == FileCode::EndOfFile) {
            break;
        }

        if (!read.status || read.bytes == 0) {
            return 97;
        }

        const FileTransfer written =
            platform::WriteStandardStream(platform::StandardStream::Output, chunk, read.bytes);
        if (!written.status || written.bytes != read.bytes) {
            return 98;
        }
    }

    const char done[] = "done";
    return platform::WriteStandardStream(platform::StandardStream::Error, done, sizeof(done) - 1)
                   .status
               ? 0
               : 99;
}

// 표준 입력이 pipe인지를 종료 코드로 알린다.
int InputKind() noexcept {
    return platform::IsStandardInputPipe() ? 41 : 42;
}

// 시간 제한 표준 입력 읽기(ReadStandardInput timeout)를 본다: 부모가 아직 아무것도 안 썼으면
// NoProgress("timeout\n"), 그다음 받은 byte를 그대로 옮기고, 입력이 닫히면 "eof\n"을 쓰고 끝난다.
int PlatformTimedInput() noexcept {
    static char chunk[256];
    const FileTransfer first = platform::ReadStandardInput(chunk, sizeof(chunk), 0);
    if (first.status.code != FileCode::NoProgress) {
        return 95;
    }

    const char timeout[] = "timeout\n";
    (void)platform::WriteStandardStream(platform::StandardStream::Output, timeout,
                                        sizeof(timeout) - 1);
    for (;;) {
        const FileTransfer read = platform::ReadStandardInput(chunk, sizeof(chunk), 50);
        if (read.status.code == FileCode::NoProgress) {
            continue;
        }

        if (read.status.code == FileCode::EndOfFile) {
            const char eof[] = "eof\n";
            return platform::WriteStandardStream(platform::StandardStream::Output, eof,
                                                 sizeof(eof) - 1)
                           .status
                       ? 0
                       : 96;
        }

        if (!read.status || read.bytes == 0) {
            return 97;
        }

        (void)platform::WriteStandardStream(platform::StandardStream::Output, chunk, read.bytes);
    }
}

int Cat() noexcept {
    static uint8 chunk[16 * 1024];
    for (;;) {
        const int64 got = ReadStandardInput(chunk, sizeof(chunk));
        if (got == 0) {
            return 0;
        }

        if (got < 0 || !WriteStandardStream(1, chunk, static_cast<usize>(got))) {
            return 94;
        }
    }
}

int Flood(usize bytes) noexcept {
    static uint8 output[4096];
    static uint8 error[4096];
    MemorySet(output, 'o', sizeof(output));
    MemorySet(error, 'e', sizeof(error));
    while (bytes != 0) {
        const usize chunk = bytes < sizeof(output) ? bytes : sizeof(output);
        if (!WriteStandardStream(1, output, chunk) || !WriteStandardStream(2, error, chunk)) {
            return 95;
        }

        bytes -= chunk;
    }

    return 0;
}

// 부모가 끝낼 때까지 쉬지 않고 출력한다(읽는 쪽이 계속 바쁜 상태에서 시간 초과를 시험한다).
int Spew() noexcept {
    static uint8 output[16 * 1024];
    MemorySet(output, 's', sizeof(output));
    while (WriteStandardStream(1, output, sizeof(output))) {
    }

    return 0;
}

int WorkingDirectory() noexcept {
    char path[4096];
    usize bytes = 0;
    if (!GetStandardDirectory(StandardDirectory::Working, path, sizeof(path), bytes)) {
        return 97;
    }

    return WriteStandardStream(1, path, bytes) ? 0 : 97;
}

int SpawnDescendant(const char* then) noexcept {
    const uint32 descendant = SpawnSleepingDescendant();
    if (descendant == 0) {
        return 98;
    }

    char line[32];
    snprintf(line, sizeof(line), "%u\n", descendant);
    if (!WriteText(1, line)) {
        return 98;
    }

    if (Equal(then, "wait")) {
        SleepFor(60'000);
    }

    return 0;
}

// 이 실행 파일을 "streams" 모드로 표준 출력·오류를 물려주어 띄운다. 바깥 부모가 Inherit가 실제로
// 자기 pipe까지 이어지는지 확인한다.
int InheritChild() noexcept {
    char path[4096];
    usize bytes = 0;
    if (!GetExecutablePath(path, sizeof(path), bytes)) {
        return 80;
    }

    const ProcessArgument arguments[] = {{"--process-probe", 15}, {"streams", 7}};
    ProcessStartInfo info;
    info.executable = path;
    info.executableBytes = bytes;
    info.arguments = arguments;
    info.argumentCount = 2;
    info.output = ProcessStreamMode::Inherit;
    info.error = ProcessStreamMode::Inherit;
    Process child;
    if (!child.Start(info) || child.Wait(30'000) != WaitResult::Signaled) {
        return 81;
    }

    ProcessExit exit;
    return child.GetExit(exit) && exit.kind == ProcessExitKind::Exited ? static_cast<int>(exit.code)
                                                                       : 82;
}

// 정해진 양의 계산을 한다. 시간이 아니라 횟수로 정하므로 끝나면 CPU 시간을 반드시 썼다.
void Burn() noexcept {
    constexpr uint32 Rounds = 200'000'000;
    volatile uint32 value = 1;
    for (uint32 round = 0; round < Rounds; ++round) {
        value = value * 1664525u + 1013904223u;
    }
}

// 같은 실행 파일을 "burn-only"로 띄우고 끝날 때까지 기다린 뒤 "ready"를 쓰고 멈춘다. 계산은 끝난
// 손자만 한다.
int BurnInChild() noexcept {
    char path[4096];
    usize bytes = 0;
    if (!GetExecutablePath(path, sizeof(path), bytes)) {
        return 84;
    }

    const ProcessArgument arguments[] = {{"--process-probe", 15}, {"burn-only", 9}};
    ProcessStartInfo info;
    info.executable = path;
    info.executableBytes = bytes;
    info.arguments = arguments;
    info.argumentCount = 2;
    info.output = ProcessStreamMode::Null;
    info.error = ProcessStreamMode::Null;
    {
        Process child;
        if (!child.Start(info) || child.Wait() != WaitResult::Signaled) {
            return 85;
        }
    }

    static_cast<void>(WriteText(1, "ready\n"));
    for (;;) {
        SleepFor(1000);
    }
}

// 쓸 수 있는 프로세서의 수를 쓰고, 스레드 하나가 CPU를 ms만큼 쓸 때까지 돈다.
int BurnFor(uint32 ms) noexcept {
    char text[32];
    snprintf(text, sizeof(text), "%u", LogicalProcessorCount());
    uint64 used = 0;
    while (used < uint64{ms} * 1'000'000) {
        if (!TryProcessCpuTime(used)) {
            return 84;
        }
    }

    return WriteText(1, text) ? 0 : 84;
}

// 표준 입력이 끝나면 0으로 끝난다. 열려 있는 것을 몇 번 본 뒤 "open\n"을 쓴다.
int WaitInputEnd() noexcept {
    constexpr uint32 OpenChecks = 3;
    if (!IsStandardInputPipe()) {
        return 85;
    }

    static StandardInputEndWatch input;
    uint64 nowNs = StandardInputEndWatch::CheckIntervalNs;
    for (uint32 check = 0; !input.HasEnded(nowNs); ++check) {
        // 간격이 차기 전에는 읽지 않으므로 끝났어도 모른다.
        if (input.HasEnded(nowNs + StandardInputEndWatch::CheckIntervalNs - 1)) {
            return 86;
        }

        if (check == OpenChecks && !WriteText(1, "open\n")) {
            return 84;
        }

        nowNs += StandardInputEndWatch::CheckIntervalNs;
        SleepFor(1);
    }

    return input.HasEnded(nowNs) ? 0 : 87;
}

int Priority() noexcept {
    char text[32];
    snprintf(text, sizeof(text), "%d", static_cast<int>(CurrentPriorityRank()));
    return WriteText(1, text) ? 0 : 83;
}

// DynamicLibrary 음성 시험의 자식 쪽이다(DynamicLibraryTests.cpp). 부모가 작업 디렉터리를 의존
// DLL이 있는 디렉터리로 두고 띄운다. 마지막 인자(dir)가 있으면 PATH 맨 앞에도 더한다. how가
// "rocks"면 DynamicLibrary::Open, "default"면 OS 기본 검색(대조군)으로 연다. 열리면 0, NotFound면
// 10, 그 밖의 실패는 11, 준비 실패는 12다. 경로는 UTF-8로 다시 읽는다(Windows main argv는 ANSI다).
int OpenDynamicLibrary(int argc, const char* const* argv) noexcept {
    static char storage[16 * 1024];
    const char* arguments[8];
    const usize count = ReadUtf8Arguments(argc, argv, storage, sizeof(storage), arguments, 8);
    if (count != 5 && count != 6) {
        return 12;
    }

    if (count == 6 && !PrependSearchPath(arguments[5])) {
        return 12;
    }

    const char* path = arguments[4];
    if (Equal(arguments[3], "default")) {
        return LoadWithDefaultSearch(path) ? 0 : 11;
    }

    DynamicLibrary library;
    const FileStatus opened = library.Open(path);
    if (opened) {
        return library.Close() ? 0 : 11;
    }

    return opened.code == FileCode::NotFound ? 10 : 11;
}

// gate 파일이 없어질 때까지 기다린 뒤 0으로 끝난다(분리 실행 시험의 손자 — 시험이 gate를 지워 끝을
// 정한다). gate 경로는 UTF-8로 다시 읽는다.
int WaitGate(int argc, const char* const* argv) noexcept {
    static char storage[8 * 1024];
    const char* arguments[8];
    if (ReadUtf8Arguments(argc, argv, storage, sizeof(storage), arguments, 8) != 4) {
        return 70;
    }

    const char* gate = arguments[3];
    FileInfo info;
    while (PhysicalFileSystem().Stat(gate, strlen(gate), info)) {
        SleepFor(10);
    }

    return 0;
}

// 이 실행 파일을 "wait-gate <gate>"로 분리 실행하고 "<pid> <boundToParentJob 0|1>\n"을 쓴다.
int DetachGated(int argc, const char* const* argv) noexcept {
    static char storage[8 * 1024];
    const char* arguments[8];
    if (ReadUtf8Arguments(argc, argv, storage, sizeof(storage), arguments, 8) != 4) {
        return 71;
    }

    char path[4096];
    usize bytes = 0;
    if (!GetExecutablePath(path, sizeof(path), bytes)) {
        return 72;
    }

    const char* gate = arguments[3];
    const ProcessArgument childArguments[] = {
        {"--process-probe", 15}, {"wait-gate", 9}, {gate, strlen(gate)}};
    ProcessStartInfo info;
    info.executable = path;
    info.executableBytes = bytes;
    info.arguments = childArguments;
    info.argumentCount = 3;
    info.output = ProcessStreamMode::Null;
    info.error = ProcessStreamMode::Null;
    DetachedProcess launched;
    if (!LaunchDetachedProcess(info, launched)) {
        return 73;
    }

    char line[48];
    snprintf(line, sizeof(line), "%u %d\n", launched.processId, launched.boundToParentJob ? 1 : 0);
    return WriteText(1, line) ? 0 : 74;
}

// 로컬 채널을 열고 "ready\n"을 쓴 뒤, 연결마다 받은 byte를 그대로 돌려준다. 스스로 끝나지 않는다
// (LocalChannelTests.cpp가 강제 종료해 정리하지 못한 채널을 만든다).
int ChannelEcho(const char* prefix) noexcept {
    LocalListener listener;
    if (!listener.Open(prefix, strlen(prefix)) || !WriteText(1, "ready\n")) {
        return 60;
    }

    LocalConnection connection;
    while (listener.Accept(connection)) {
        char chunk[4096];
        for (;;) {
            const FileTransfer read = connection.Read(chunk, sizeof(chunk));
            if (!read.status || !connection.Write(chunk, read.bytes).status) {
                break;
            }
        }

        connection.Close();
    }

    return 61;
}

} // namespace

// probe 모드:
//   exit <code>                 종료 코드를 그대로 돌려준다.
//   echo-args <arg>...          받은 인자를 "<길이>:<byte>;"로 표준 출력에 쓴다(UTF-8 원문 대조).
//   cat                         표준 입력을 EOF까지 표준 출력으로 옮긴다.
//   flood <bytes>               표준 출력에 'o', 표준 오류에 'e'를 bytes씩 번갈아 쓴다.
//   spew                        쓰기가 실패할 때까지 표준 출력에 쓴다.
//   streams                     "out1"(출력) "err1"(오류) "out2"(출력)를 이 순서로 쓴다.
//   sleep <ms>                  기다린 뒤 0으로 끝난다.
//   block                       표준 출력에 "ready\n"을 쓰고 스스로 끝나지 않는다(부모가
//                               강제 종료해야 끝난다). 시간 초과 시험이 진행과 경쟁하지 않게 한다.
//   burn-only                   정해진 양의 계산을 하고 0으로 끝난다.
//   burn-in-child               손자에게 burn-only를 시키고 끝나면 "ready\n"을 쓰고
//   멈춘다(block처럼
//                               부모가 끝낸다).
//   cwd                         현재 디렉터리를 표준 출력에 쓴다.
//   spawn-descendant wait|exit  같은 job·그룹의 손자를 띄우고 PID를 "<pid>\n"으로 쓴다.
//                               wait면 기다리고 exit면 바로 끝난다(손자는 출력을 잡고 있다).
//   inherit-child               "streams" 손자에게 표준 스트림을 물려주고 그 종료 코드로 끝난다.
//   priority                    자기 우선순위 순위(CurrentPriorityRank)를 쓴다.
//   burn <ms>                   CPU를 ms만큼 쓰고 LogicalProcessorCount를 쓴다.
//   input-end                   표준 입력이 끝날 때까지 기다린다(StandardInputEndWatch).
//   handle-check <h> <id>       handle·fd 값 h가 파일 id를 가리키면 0(물려받음), 아니면 1이다.
//   signal-self                 자신에게 SIGTERM을 보낸다(신호가 없는 플랫폼은 77).
//   crash                       중단점으로 끝난다(처리되지 않은 예외·SIGTRAP).
//   parent-alive <pid>          IsProcessRunning(pid)이면 0, 아니면 1이다.
//   wait-gate <gate>            gate 파일이 없어질 때까지 기다린 뒤 0으로 끝난다.
//   channel-echo <prefix>       로컬 채널을 열고 받은 byte를 돌려준다(강제 종료로 끝난다).
//   detach-gated <gate>         "wait-gate <gate>"를 분리 실행하고 "<pid> <bound 0|1>\n"을 쓴다.
//   dynamic-library <how> <path> [dir]
//                               DynamicLibrary 음성 시험(OpenDynamicLibrary 주석).
int RunProcessProbe(int argc, const char* const* argv) noexcept {
    if (argc < 3) {
        return 90;
    }

    const char* mode = argv[2];
    if (Equal(mode, "exit") && argc == 4) {
        return atoi(argv[3]);
    }

    if (Equal(mode, "echo-args")) {
        return EchoArguments(argc, argv);
    }

    if (Equal(mode, "cat")) {
        return Cat();
    }

    if (Equal(mode, "platform-cat")) {
        return PlatformCat();
    }

    if (Equal(mode, "input-kind")) {
        return InputKind();
    }

    if (Equal(mode, "timed-input")) {
        return PlatformTimedInput();
    }

    if (Equal(mode, "flood") && argc == 4) {
        return Flood(static_cast<usize>(strtoull(argv[3], nullptr, 10)));
    }

    if (Equal(mode, "spew")) {
        return Spew();
    }

    if (Equal(mode, "streams")) {
        return WriteText(1, "out1") && WriteText(2, "err1") && WriteText(1, "out2") ? 0 : 96;
    }

    if (Equal(mode, "sleep") && argc == 4) {
        SleepFor(static_cast<uint32>(strtoul(argv[3], nullptr, 10)));
        return 0;
    }

    if (Equal(mode, "block")) {
        // 표준 출력이 Null이면 쓰기가 실패해도 그대로 기다린다(표지는 출력을 받는 시험만 본다).
        static_cast<void>(WriteText(1, "ready\n"));
        for (;;) {
            SleepFor(1000);
        }
    }

    if (Equal(mode, "burn-only")) {
        Burn();
        return 0;
    }

    if (Equal(mode, "burn-in-child")) {
        return BurnInChild();
    }

    if (Equal(mode, "cwd")) {
        return WorkingDirectory();
    }

    if (Equal(mode, "spawn-descendant") && argc == 4) {
        return SpawnDescendant(argv[3]);
    }

    if (Equal(mode, "inherit-child")) {
        return InheritChild();
    }

    if (Equal(mode, "burn") && argc == 4) {
        return BurnFor(static_cast<uint32>(strtoul(argv[3], nullptr, 10)));
    }

    if (Equal(mode, "input-end")) {
        return WaitInputEnd();
    }

    if (Equal(mode, "priority")) {
        return Priority();
    }

    if (Equal(mode, "handle-check") && argc == 5) {
        const auto handle = static_cast<uptr>(strtoull(argv[3], nullptr, 10));
        const auto identity = static_cast<uint64>(strtoull(argv[4], nullptr, 10));
        return HandleRefersToFile(handle, identity) ? 0 : 1;
    }

    if (Equal(mode, "signal-self")) {
        if (!RaiseTerminateSignal()) {
            return 77;
        }

        SleepFor(10'000);
        return 78;
    }

    if (Equal(mode, "crash")) {
        // 디버거가 없으면 처리되지 않은 중단점 예외(Windows)·SIGTRAP(POSIX)으로 끝난다.
        ROCKS_DEBUG_BREAK();
    }

    if (Equal(mode, "wait-gate")) {
        return WaitGate(argc, argv);
    }

    if (Equal(mode, "channel-echo") && argc == 4) {
        return ChannelEcho(argv[3]);
    }

    if (Equal(mode, "detach-gated")) {
        return DetachGated(argc, argv);
    }

    if (Equal(mode, "parent-alive") && argc == 4) {
        return IsProcessRunning(static_cast<uint32>(strtoul(argv[3], nullptr, 10))) ? 0 : 1;
    }

    if (Equal(mode, "dynamic-library") && (argc == 5 || argc == 6)) {
        return OpenDynamicLibrary(argc, argv);
    }

    return 99;
}

} // namespace rocks::test
