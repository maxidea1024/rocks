#include <cstdio>
#include <cstring>

#include <Core/Diagnostics/LogCategory.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>
#include <EditorBackend/ProjectBuild/SdkBuildTool.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

// 프로젝트 다시 빌드 시험이다(Docs/Design/RocksStrata 30.4절 7 ST7d2): 가짜 빌드 프로세스로 인자,
// 읽기 경계를 넘는 줄 나누기·CRLF·긴 줄 잘림·잘못된 UTF-8, 마지막 줄 고리, 종료 코드
// 성공·실패·비정상, 끝남 전 EOF, Pump 읽기 상한, 취소, 시작 실패·Busy·빈 입력, 읽기 실패를 본다.
// FindSdkBuildTool은 임시 폴더(SDK 모양)로 찾음·없음·손상·폴더 없는 이름을 본다.
namespace project_rebuild_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr usize MaxChunks = 32;
constexpr usize MaxRecordedLines = 32;
constexpr usize ArgumentTextBytes = 8192;
constexpr uint32 FakeNativeError = 5;
// 저장 compile 요청이 쓰는 시험 로그 카테고리다(요청이 고른다 — 32.93절 f-D2).
constexpr LogCategory SparksTestLog{"SparksTest"};

// 출력 조각을 차례로 돌려주는 가짜 빌드 프로세스다. 한 번 읽기는 조각 하나를 넘지 않는다.
class FakeBuildProcess final : public ProjectBuildProcess {
public:
    platform::FileStatus Start(StringView tool,
                               Span<const StringView> arguments) noexcept override {
        ++starts;
        toolBytes = 0;
        argumentCount = 0;
        usize used = 0;
        for (usize index = 0; index < tool.ByteCount() && index < sizeof(toolText); ++index) {
            toolText[toolBytes++] = tool.Data()[index];
        }

        for (const StringView argument : arguments) {
            if (argumentCount >= MaxRecordedLines ||
                used + argument.ByteCount() > ArgumentTextBytes) {
                CHECK(!"fake argument storage is full");
                break;
            }

            memcpy(argumentText + used, argument.Data(), argument.ByteCount());
            argumentViews[argumentCount++] = StringView(argumentText + used, argument.ByteCount());
            used += argument.ByteCount();
        }

        return startStatus;
    }

    platform::FileTransfer ReadOutput(Span<char> buffer) noexcept override {
        if (readFailure) {
            return {
                .status = {.code = platform::FileCode::SystemError, .nativeError = FakeNativeError},
                .bytes = 0};
        }

        if (cursor < chunkCount) {
            const StringView chunk = chunks[cursor];
            const usize remaining = chunk.ByteCount() - offset;
            const usize bytes = remaining < buffer.Size() ? remaining : buffer.Size();
            memcpy(buffer.Data(), chunk.Data() + offset, bytes);
            offset += bytes;
            if (offset == chunk.ByteCount()) {
                ++cursor;
                offset = 0;
            }

            return {.status = {}, .bytes = bytes};
        }

        return {.status = {.code = ended ? platform::FileCode::EndOfFile
                                         : platform::FileCode::NoProgress,
                           .nativeError = 0},
                .bytes = 0};
    }

    bool TryGetExit(ProjectBuildExit& exit) noexcept override {
        if (!hasExit) {
            return false;
        }

        exit = exitValue;
        return true;
    }

    void Terminate() noexcept override {
        ++terminates;
        hasExit = true;
        exitValue = {.exited = false, .code = 1};
    }

    void Push(StringView chunk) noexcept {
        REQUIRE(chunkCount < MaxChunks);
        chunks[chunkCount++] = chunk;
    }

    void Exit(uint32 code) noexcept {
        hasExit = true;
        exitValue = {.exited = true, .code = code};
    }

    StringView Tool() const noexcept {
        return StringView(toolText, toolBytes);
    }

    platform::FileStatus startStatus{};
    bool readFailure = false;
    bool ended = false;
    bool hasExit = false;
    ProjectBuildExit exitValue{};
    usize starts = 0;
    usize terminates = 0;
    StringView chunks[MaxChunks];
    usize chunkCount = 0;
    usize cursor = 0;
    usize offset = 0;
    char toolText[512]{};
    usize toolBytes = 0;
    char argumentText[ArgumentTextBytes]{};
    StringView argumentViews[MaxRecordedLines];
    usize argumentCount = 0;
};

// 받은 줄을 모으는 listener다. MaxRecordedLines 뒤의 줄은 세기만 한다(totalLines).
class RecordingListener final : public ProjectRebuildListener {
public:
    void OnOutputLine(StringView line, bool truncated) noexcept override {
        ++totalLines;
        if (lineCount >= MaxRecordedLines) {
            return;
        }

        REQUIRE(line.ByteCount() <= ProjectRebuild::MaxLineBytes);
        memcpy(lines[lineCount], line.Data(), line.ByteCount());
        lineBytes[lineCount] = line.ByteCount();
        truncatedFlags[lineCount] = truncated;
        ++lineCount;
    }

    void OnFinished(const ProjectRebuild& rebuild) noexcept override {
        ++finishedCount;
        finishedState = rebuild.State();
    }

    StringView Line(usize index) const noexcept {
        return StringView(lines[index], lineBytes[index]);
    }

    char lines[MaxRecordedLines][ProjectRebuild::MaxLineBytes]{};
    usize lineBytes[MaxRecordedLines]{};
    bool truncatedFlags[MaxRecordedLines]{};
    usize lineCount = 0;
    usize totalLines = 0;
    usize finishedCount = 0;
    ProjectRebuildState finishedState = ProjectRebuildState::Idle;
};

constexpr ProjectRebuildRequest TestRequest{
    .tool = "C:/Sdk/Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe",
    .sdkRoot = "C:/Sdk",
    .projectDirectory = "D:/Games/EdGame",
    .projectName = "EdGame",
    .configuration = "Development",
};

bool Contains(StringView text, StringView part) noexcept {
    if (part.ByteCount() > text.ByteCount()) {
        return false;
    }

    for (usize start = 0; start + part.ByteCount() <= text.ByteCount(); ++start) {
        if (memcmp(text.Data() + start, part.Data(), part.ByteCount()) == 0) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(ProjectRebuild_PassesSdkProjectTargetAndConfiguration) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    REQUIRE(rebuild.Start(TestRequest));
    CHECK(rebuild.State() == ProjectRebuildState::Running);
    CHECK(process.starts == 1);
    CHECK(process.Tool() == TestRequest.tool);
    const StringView expected[] = {"game",         "--sdk",           "C:/Sdk",
                                   "--project",    "D:/Games/EdGame", "--target",
                                   "EdGameEditor", "--configuration", "Development"};
    REQUIRE(process.argumentCount == ProjectRebuild::CommandArgumentCount);
    REQUIRE(rebuild.ArgumentCountUsed() == ProjectRebuild::CommandArgumentCount);
    for (usize index = 0; index < ProjectRebuild::CommandArgumentCount; ++index) {
        CHECK(process.argumentViews[index] == expected[index]);
        CHECK(rebuild.Argument(index) == expected[index]);
    }

    CHECK(rebuild.Argument(ProjectRebuild::CommandArgumentCount).IsEmpty());
    CHECK(rebuild.Command() == ProjectToolCommand::Game);
}

// 저장 compile 명령은 `sparks`로 같은 인자 모양이고, 요청의 로그 카테고리로 줄과 결과를 남긴다
// (Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D2). 다음 Start(기본 요청)는 다시 `game`이다.
TEST(ProjectRebuild_SparksArguments) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    ProjectRebuildRequest request = TestRequest;
    request.command = ProjectToolCommand::Sparks;
    request.log = &SparksTestLog;
    REQUIRE(rebuild.Start(request));
    CHECK(rebuild.Command() == ProjectToolCommand::Sparks);
    const StringView expected[] = {"sparks",       "--sdk",           "C:/Sdk",
                                   "--project",    "D:/Games/EdGame", "--target",
                                   "EdGameEditor", "--configuration", "Development"};
    REQUIRE(process.argumentCount == ProjectRebuild::CommandArgumentCount);
    for (usize index = 0; index < ProjectRebuild::CommandArgumentCount; ++index) {
        CHECK(process.argumentViews[index] == expected[index]);
    }

    process.Push("Main.spark:3:1: error: unknown name\n");
    process.Exit(1);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Failed);
    CHECK(listener.lineCount == 1);
    CHECK(listener.finishedCount == 1);

    REQUIRE(rebuild.Start(TestRequest));
    CHECK(rebuild.Command() == ProjectToolCommand::Game);
    CHECK(rebuild.Argument(0) == "game");
    CHECK(process.argumentViews[0] == "game");
}

TEST(ProjectRebuild_SplitsLinesAcrossReadsAndStripsCarriageReturn) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    process.Push("Buil");
    process.Push("ding EdGame\r");
    process.Push("\nline two\n\nmid\rdle\ntail");
    rebuild.Pump(listener);
    // 끝남을 보지 않았으므로 끝 조각(tail)은 아직 줄이 아니다.
    REQUIRE(listener.lineCount == 4);
    CHECK(listener.Line(0) == "Building EdGame");
    CHECK(listener.Line(1) == "line two");
    CHECK(listener.Line(2).IsEmpty());
    CHECK(listener.Line(3) == "mid\rdle");
    CHECK(listener.finishedCount == 0);
    CHECK(rebuild.State() == ProjectRebuildState::Running);

    process.Exit(0);
    rebuild.Pump(listener);
    REQUIRE(listener.lineCount == 5);
    CHECK(listener.Line(4) == "tail");
    CHECK(!listener.truncatedFlags[4]);
    CHECK(listener.finishedCount == 1);
    CHECK(listener.finishedState == ProjectRebuildState::Succeeded);
    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);
    CHECK(rebuild.ExitCode() == 0);
    CHECK(rebuild.FailureText().IsEmpty());

    // 끝난 뒤 Pump는 할 일이 없다.
    rebuild.Pump(listener);
    CHECK(listener.finishedCount == 1);
}

TEST(ProjectRebuild_TruncatesLongLinesAtTheLimit) {
    static char exact[ProjectRebuild::MaxLineBytes + 2];
    memset(exact, 'a', ProjectRebuild::MaxLineBytes);
    exact[ProjectRebuild::MaxLineBytes] = '\r';
    exact[ProjectRebuild::MaxLineBytes + 1] = '\n';
    static char longer[ProjectRebuild::MaxLineBytes + 12];
    memset(longer, 'b', sizeof(longer) - 1);
    longer[sizeof(longer) - 1] = '\n';
    static char crInside[ProjectRebuild::MaxLineBytes + 3];
    memset(crInside, 'c', ProjectRebuild::MaxLineBytes);
    crInside[ProjectRebuild::MaxLineBytes] = '\r';
    crInside[ProjectRebuild::MaxLineBytes + 1] = 'x';
    crInside[ProjectRebuild::MaxLineBytes + 2] = '\n';

    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    process.Push(StringView(exact, sizeof(exact)));
    process.Push(StringView(longer, sizeof(longer)));
    process.Push(StringView(crInside, sizeof(crInside)));
    process.Exit(0);
    rebuild.Pump(listener);
    REQUIRE(listener.lineCount == 3);
    // 칸을 꼭 채운 줄 뒤의 CRLF는 줄 끝이다(잘림 아님).
    CHECK(listener.lineBytes[0] == ProjectRebuild::MaxLineBytes);
    CHECK(!listener.truncatedFlags[0]);
    CHECK(listener.lineBytes[1] == ProjectRebuild::MaxLineBytes);
    CHECK(listener.truncatedFlags[1]);
    // 칸 밖 CR 뒤에 내용이 더 오면 잘림이다.
    CHECK(listener.lineBytes[2] == ProjectRebuild::MaxLineBytes);
    CHECK(listener.truncatedFlags[2]);
    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);
}

TEST(ProjectRebuild_ReplacesInvalidUtf8) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    const char bytes[] = {'o',
                          'k',
                          ' ',
                          static_cast<char>(0xC7),
                          static_cast<char>(0xD1),
                          ' ',
                          static_cast<char>(0xEA),
                          static_cast<char>(0xB0),
                          static_cast<char>(0x80),
                          '\n'};
    process.Push(StringView(bytes, sizeof(bytes)));
    process.Exit(0);
    rebuild.Pump(listener);
    REQUIRE(listener.lineCount == 1);
    CHECK(listener.Line(0) == "ok ?? \xEA\xB0\x80");
}

TEST(ProjectRebuild_KeepsTheLastEightLines) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    process.Push("0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n");
    process.Exit(0);
    rebuild.Pump(listener);
    CHECK(listener.lineCount == 10);
    REQUIRE(rebuild.LastLineCount() == ProjectRebuild::LastLineCapacity);
    const StringView expected[] = {"2", "3", "4", "5", "6", "7", "8", "9"};
    for (usize index = 0; index < ProjectRebuild::LastLineCapacity; ++index) {
        CHECK(rebuild.LastLine(index) == expected[index]);
    }

    CHECK(rebuild.LastLine(ProjectRebuild::LastLineCapacity).IsEmpty());

    // 다시 Start하면 결과와 마지막 줄을 비운다.
    REQUIRE(rebuild.Start(TestRequest));
    CHECK(rebuild.LastLineCount() == 0);
    CHECK(rebuild.State() == ProjectRebuildState::Running);
}

TEST(ProjectRebuild_NonZeroAndAbnormalExitsFail) {
    {
        FakeBuildProcess process;
        ProjectRebuild rebuild(process);
        RecordingListener listener;
        REQUIRE(rebuild.Start(TestRequest));
        process.Push("error: something\n");
        process.Exit(3);
        rebuild.Pump(listener);
        CHECK(rebuild.State() == ProjectRebuildState::Failed);
        CHECK(listener.finishedState == ProjectRebuildState::Failed);
        CHECK(rebuild.ExitCode() == 3);
        CHECK(rebuild.FailureText() == "The build tool exited with code 3");
        CHECK(rebuild.LastLine(0) == "error: something");
    }

    {
        FakeBuildProcess process;
        ProjectRebuild rebuild(process);
        RecordingListener listener;
        REQUIRE(rebuild.Start(TestRequest));
        process.hasExit = true;
        process.exitValue = {.exited = false, .code = 9};
        rebuild.Pump(listener);
        CHECK(rebuild.State() == ProjectRebuildState::Failed);
        CHECK(rebuild.ExitCode() == 0);
        CHECK(rebuild.FailureText() == "The build tool ended abnormally (code 9)");
    }
}

TEST(ProjectRebuild_EndOfOutputWaitsForExit) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    process.Push("done");
    process.ended = true;
    rebuild.Pump(listener);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Running);
    CHECK(listener.lineCount == 0);
    CHECK(listener.finishedCount == 0);

    process.Exit(0);
    rebuild.Pump(listener);
    REQUIRE(listener.lineCount == 1);
    CHECK(listener.Line(0) == "done");
    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);
}

TEST(ProjectRebuild_LimitsBytesReadPerPump) {
    static char flood[ProjectRebuild::MaxReadBytesPerPump * 2];
    for (usize index = 0; index < sizeof(flood); ++index) {
        flood[index] = (index % 64) == 63 ? '\n' : 'f';
    }

    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    process.Push(StringView(flood, sizeof(flood)));
    process.Exit(0);
    rebuild.Pump(listener);
    // 상한에서 멈추므로 끝남을 보았어도 아직 끝내지 않는다.
    CHECK(rebuild.State() == ProjectRebuildState::Running);
    CHECK(listener.finishedCount == 0);
    rebuild.Pump(listener);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);
    CHECK(listener.finishedCount == 1);
    CHECK(listener.totalLines == sizeof(flood) / 64);
}

TEST(ProjectRebuild_CancelTerminatesAndReportsCancelled) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    process.Push("compiling\n");
    rebuild.Pump(listener);
    rebuild.Cancel();
    rebuild.Cancel();
    CHECK(process.terminates == 1);
    CHECK(rebuild.State() == ProjectRebuildState::Running);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Cancelled);
    CHECK(listener.finishedState == ProjectRebuildState::Cancelled);
    CHECK(rebuild.FailureText().IsEmpty());

    // 끝난 뒤 Cancel은 할 일이 없다.
    rebuild.Cancel();
    CHECK(process.terminates == 1);
}

TEST(ProjectRebuild_StartFailureBusyAndEmptyInput) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    ProjectRebuildRequest empty = TestRequest;
    empty.configuration = {};
    auto rejected = rebuild.Start(empty);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(rebuild.State() == ProjectRebuildState::Idle);
    CHECK(process.starts == 0);

    process.startStatus = {.code = platform::FileCode::NotFound, .nativeError = 2};
    auto failed = rebuild.Start(TestRequest);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::NotFound);
    CHECK(rebuild.State() == ProjectRebuildState::Failed);
    CHECK(Contains(rebuild.FailureText(), TestRequest.tool));
    CHECK(Contains(rebuild.FailureText(), "OS error 2"));

    process.startStatus = {};
    REQUIRE(rebuild.Start(TestRequest));
    CHECK(rebuild.FailureText().IsEmpty());
    auto busy = rebuild.Start(TestRequest);
    REQUIRE(!busy);
    CHECK(busy.Error() == ErrorCode::Busy);
    CHECK(rebuild.State() == ProjectRebuildState::Running);
    CHECK(process.starts == 2);
}

TEST(ProjectRebuild_ReadFailureTerminatesAndFails) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    process.readFailure = true;
    rebuild.Pump(listener);
    CHECK(process.terminates == 1);
    CHECK(rebuild.State() == ProjectRebuildState::Running);
    rebuild.Pump(listener);
    CHECK(process.terminates == 1);
    CHECK(rebuild.State() == ProjectRebuildState::Failed);
    CHECK(Contains(rebuild.FailureText(), "Could not read the build tool output"));
}

namespace {

// 시험 SDK 폴더다(현재 폴더 아래 `rocks-sdk-tool-<tag>-<pid>` — 끝나면 지운다).
struct TempSdk {
    explicit TempSdk(const char* tag) noexcept {
        const int count = snprintf(root, sizeof(root), "rocks-sdk-tool-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
    }

    ~TempSdk() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    // root 아래 relative를 path에 쓴다.
    StringView Path(const char* relative, char* path, usize capacity) const noexcept {
        const int count = snprintf(path, capacity, "%s/%s", root, relative);
        if (count <= 0 || static_cast<usize>(count) >= capacity) {
            CHECK(!"temporary SDK path is too long");
            return {};
        }

        return StringView(path, static_cast<usize>(count));
    }

    // root 아래 relative에 빈 파일을 만든다(부모 폴더도).
    bool Touch(const char* relative) const noexcept {
        char path[512];
        const StringView full = Path(relative, path, sizeof(path));
        if (full.IsEmpty()) {
            return false;
        }

        usize slash = full.ByteCount();
        while (slash > 0 && path[slash - 1] != '/') {
            --slash;
        }

        platform::FileSystem& files = platform::PhysicalFileSystem();
        if (!platform::MakeDirectoryTree(files, path, slash - 1)) {
            return false;
        }

        platform::File file;
        if (!file.Open(files, path, full.ByteCount(), platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        return static_cast<bool>(file.Close());
    }

    char root[96] = {};
    usize rootBytes = 0;
    bool made = false;
};

constexpr const char* StrataInSdk = "Configurations/Development/Editor/bin/RocksStrata.exe";

} // namespace

TEST(SdkBuildTool_FindsTheToolBesideTheManifestAbove) {
    TempSdk sdk("found");
    REQUIRE(sdk.made);
    REQUIRE(sdk.Touch("rocks-sdk.json"));
    char toolRelative[128];
    snprintf(toolRelative, sizeof(toolRelative), "%.*s",
             static_cast<int>(SdkBuildToolPath.ByteCount()), SdkBuildToolPath.Data());
    REQUIRE(sdk.Touch(toolRelative));

    char executable[512];
    const StringView executablePath = sdk.Path(StrataInSdk, executable, sizeof(executable));
    SdkBuildTool tool;
    REQUIRE(FindSdkBuildTool(executablePath, tool));
    CHECK(tool.SdkRoot() == StringView(sdk.root, sdk.rootBytes));
    char expectedTool[512];
    CHECK(tool.Tool() == sdk.Path(toolRelative, expectedTool, sizeof(expectedTool)));

    // 뒤쪽 '\\' 구분자도 받는다.
    char backslashed[512];
    const int count =
        snprintf(backslashed, sizeof(backslashed),
                 "%s\\Configurations\\Development\\Editor\\bin\\RocksStrata.exe", sdk.root);
    REQUIRE(count > 0);
    SdkBuildTool again;
    REQUIRE(FindSdkBuildTool(StringView(backslashed, static_cast<usize>(count)), again));
    CHECK(again.SdkRoot() == StringView(sdk.root, sdk.rootBytes));
}

TEST(SdkBuildTool_ReportsMissingManifestToolAndBareName) {
    TempSdk sdk("missing");
    REQUIRE(sdk.made);
    char executable[512];
    const StringView executablePath = sdk.Path(StrataInSdk, executable, sizeof(executable));

    SdkBuildTool tool;
    auto notFound = FindSdkBuildTool(executablePath, tool);
    REQUIRE(!notFound);
    CHECK(notFound.Error() == ErrorCode::NotFound);
    CHECK(tool.Tool().IsEmpty());
    CHECK(tool.SdkRoot().IsEmpty());

    // manifest는 있는데 도구가 없으면 SDK 손상이다.
    REQUIRE(sdk.Touch("rocks-sdk.json"));
    auto corrupt = FindSdkBuildTool(executablePath, tool);
    REQUIRE(!corrupt);
    CHECK(corrupt.Error() == ErrorCode::CorruptData);
    CHECK(tool.Tool().IsEmpty());

    auto bare = FindSdkBuildTool("RocksStrata.exe", tool);
    REQUIRE(!bare);
    CHECK(bare.Error() == ErrorCode::InvalidArgument);
}

} // namespace project_rebuild_tests_file
