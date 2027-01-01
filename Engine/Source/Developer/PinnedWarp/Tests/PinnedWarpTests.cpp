#include <PinnedWarp/PinnedWarp.h>
#include <Platform/Clock.h>
#include <Platform/DynamicLibrary.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <ThirdPartyStore/ThirdPartyStore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace rocks;

// 고정한 WARP(Docs/Design/PinnedWarp.ko.md)를 올리는 경로다. 한 프로세스는 WARP 하나만 쓰고 다른
// 시험이 이미 장치를 만들었을 수 있으므로, 올리는 시험은 자식 프로세스(pinned-warp probe)에서 한다.
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace pinned_warp_tests_file {

namespace {

using namespace rocks::platform;
using namespace rocks::test;
using namespace rocks::warp;

constexpr uint32 ProbeTimeout = 60'000;
constexpr uint32 ProbeNotRun = 1000;
// probe의 종료 코드다. 그 밖에는 CodeBase + PinnedWarpCode다(Success면 올리고 확인까지 했다).
constexpr int ProbeBadArguments = 40;
constexpr int ProbeNotPinned = 41;
constexpr int ProbeLeftWarpLoaded = 42;
constexpr int CodeBase = 10;

constexpr uint32 Expected(PinnedWarpCode code) noexcept {
    return static_cast<uint32>(CodeBase) + static_cast<uint32>(code);
}

// 인자는 "<mode> <저장소 루트>"다. mode가 "system-first"면 Windows의 WARP를 먼저 올린다.
int PinnedWarpProbe(int argc, const char* const* argv) noexcept {
    static char storage[8 * 1024];
    const char* arguments[8];
    const usize count = ReadUtf8Arguments(argc, argv, storage, sizeof(storage), arguments, 8);
    if (count != 5) {
        return ProbeBadArguments;
    }

    const bool systemFirst = strcmp(arguments[3], "system-first") == 0;
    DynamicLibrary system;
    if (systemFirst && !system.OpenSystem("d3d10warp.dll")) {
        return ProbeBadArguments;
    }

    const PinnedWarpStatus loaded = LoadPinnedWarp(arguments[4], strlen(arguments[4]));
    LoadedWarp used;
    const bool any = QueryLoadedWarp(used);
    if (loaded) {
        // 다시 불러도 같은 파일이다.
        return any && IsPinnedWarp(used) && used.path[0] != '\0' &&
                       LoadPinnedWarp(arguments[4], strlen(arguments[4]))
                   ? CodeBase
                   : ProbeNotPinned;
    }

    // 실패하면 아무것도 올리지 않는다(먼저 올린 Windows의 판만 남는다).
    if (used.count != (systemFirst ? 1u : 0u)) {
        return ProbeLeftWarpLoaded;
    }

    return CodeBase + static_cast<int>(loaded.code);
}

const bool PinnedWarpProbeRegistered = RegisterProcessProbe("pinned-warp", &PinnedWarpProbe);

uint32 RunProbe(const char* mode, const char* storeRoot) noexcept {
    char executable[4096];
    usize executableBytes = 0;
    if (!GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return ProbeNotRun;
    }

    const ProcessArgument arguments[] = {{"--process-probe", 15},
                                         {"pinned-warp", 11},
                                         {mode, strlen(mode)},
                                         {storeRoot, strlen(storeRoot)}};
    ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.output = ProcessStreamMode::Null;
    info.error = ProcessStreamMode::Null;
    ProcessRunOptions options;
    options.timeoutMilliseconds = ProbeTimeout;
    const ProcessRunResult run = RunProcess(info, options);
    if (!run.status || run.timedOut || run.exit.kind != ProcessExitKind::Exited) {
        return ProbeNotRun;
    }

    return run.exit.code;
}

// 이 호스트에 고정한 WARP가 없으면 SKIP을 찍고 true다.
bool SkipWithoutPinnedFile(const char* test) noexcept {
    if (PinnedWarpFile() != nullptr) {
        return false;
    }

    printf("[SKIP] %s: %s\n", test, PinnedWarpMessage(PinnedWarpCode::Unsupported));
    return true;
}

} // namespace

// 버전이 같은 파일 하나만 고정한 판이다.
TEST(PinnedWarp_RecognizesOnlyThePinnedVersion) {
    LoadedWarp loaded;
    CHECK(!IsPinnedWarp(loaded));
    // manifest의 버전 글("1.0.23")을 네 수로 읽는다. 없는 뒤쪽 수는 0이다.
    const char* text = PinnedWarpVersion();
    for (uint32& part : loaded.version) {
        char* end = nullptr;
        part = static_cast<uint32>(strtoul(text, &end, 10));
        text = *end == '.' ? end + 1 : end;
    }

    REQUIRE(*text == '\0' && loaded.version[0] != 0);

    loaded.count = 1;
    CHECK(IsPinnedWarp(loaded));
    for (usize index = 0; index < 4; ++index) {
        LoadedWarp other = loaded;
        ++other.version[index];
        CHECK(!IsPinnedWarp(other));
    }

    // 두 판이 함께 올라오면 장치가 어느 것을 쓰는지 알 수 없다.
    loaded.count = 2;
    CHECK(!IsPinnedWarp(loaded));
}

TEST(PinnedWarp_NamesTheBootstrapCommand) {
    CHECK(strstr(PinnedWarpMessage(PinnedWarpCode::NotBootstrapped),
                 third_party::BootstrapCommand) != nullptr);
    CHECK(strstr(PinnedWarpMessage(PinnedWarpCode::DigestMismatch),
                 third_party::BootstrapCommand) != nullptr);
}

// 저장소에 파일이 없거나 다르거나, 다른 WARP가 먼저 올라와 있으면 서로 다른 까닭으로 실패한다.
TEST(PinnedWarp_NeverFallsBackToAnotherWarp) {
    if (SkipWithoutPinnedFile("PinnedWarp_NeverFallsBackToAnotherWarp") ||
        !ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(PinnedWarpProbeRegistered);
    char base[512];
    usize baseBytes = 0;
    REQUIRE(GetStandardDirectory(StandardDirectory::Working, base, sizeof(base), baseBytes));
    char store[1024];
    const int storeBytes =
        snprintf(store, sizeof(store), "%s%crocks-pinned-warp-%llu", base, NativePathSeparator(),
                 static_cast<unsigned long long>(MonotonicNanoseconds()));
    REQUIRE(storeBytes > 0 && static_cast<usize>(storeBytes) < sizeof(store));
    char path[1400];
    const int directoryBytes = snprintf(path, sizeof(path), "%s%c%s", store, NativePathSeparator(),
                                        PinnedWarpFile()->storeKey);
    REQUIRE(MakeDirectoryTree(PhysicalFileSystem(), path, static_cast<usize>(directoryBytes)));

    CHECK(RunProbe("load", "relative/store") == Expected(PinnedWarpCode::InvalidArgument));
    CHECK(RunProbe("load", store) == Expected(PinnedWarpCode::NotBootstrapped));
    CHECK(RunProbe("system-first", store) == Expected(PinnedWarpCode::OtherWarpLoaded));

    snprintf(path + directoryBytes, sizeof(path) - static_cast<usize>(directoryBytes), "%c%s",
             NativePathSeparator(), PinnedWarpFile()->path);
    File stream;
    REQUIRE(stream.Open(PhysicalFileSystem(), path, strlen(path), FileOpenMode::CreateNew));
    CHECK(stream.Write("not the pinned file", 19).status);
    CHECK(stream.Close());
    CHECK(RunProbe("load", store) == Expected(PinnedWarpCode::DigestMismatch));
    CHECK(DeleteDirectoryTree(PhysicalFileSystem(), store, static_cast<usize>(storeBytes)));
}

// 완료 기준: 저장소의 파일을 올리면 그 판 하나만 올라와 있다.
TEST(PinnedWarp_LoadsThePinnedVersion) {
    if (SkipWithoutPinnedFile("PinnedWarp_LoadsThePinnedVersion") || !ProcessSpawnExpected()) {
        return;
    }

    char store[third_party::MaxStorePathBytes];
    usize storeBytes = 0;
    REQUIRE(third_party::GetStoreRoot(store, sizeof(store), storeBytes));
    const uint32 result = RunProbe("load", store);
    if (result == Expected(PinnedWarpCode::NotBootstrapped)) {
        printf("[SKIP] PinnedWarp_LoadsThePinnedVersion: %s\n",
               PinnedWarpMessage(PinnedWarpCode::NotBootstrapped));
        return;
    }

    CHECK(result == Expected(PinnedWarpCode::Success));
}

} // namespace pinned_warp_tests_file
