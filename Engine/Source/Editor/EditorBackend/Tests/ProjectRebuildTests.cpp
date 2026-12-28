#include "FakeProjectBuildProcess.h"

#include <cstdio>
#include <cstring>

#include <Core/Diagnostics/LogCategory.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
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
using project_build_test::FakeBuildProcess;
using project_build_test::FakeNativeError;

namespace {

constexpr usize MaxRecordedLines = 32;
// 저장 compile 요청이 쓰는 시험 로그 카테고리다(요청이 고른다 — 32.93절 f-D2).
constexpr LogCategory SparksTestLog{"SparksTest"};

// SparksTestLog 카테고리 기록을 센다(구조 모드가 줄을 로그에 쓰지 않음을 본다).
class SparksTestLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.category == SparksTestLog.Name() ? 1u : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 count = 0;
};

// SparksTestLogCounter를 붙인 Manual LogSystem이다(시험 하나 동안 설치).
struct SparksTestLogs {
    SparksTestLogs() noexcept : logs(allocator, MakeConfig()) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        return logs.AddSink(counter).IsOk() && logs.Start().IsOk();
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    SystemAllocator allocator;
    SparksTestLogCounter counter;
    LogSystem logs;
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
    const StringView expected[] = {
        "game",     "--sdk",        "C:/Sdk",          "--project",   "D:/Games/EdGame",
        "--target", "EdGameEditor", "--configuration", "Development", "--cancel-signal",
        "stdin"};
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
    const StringView expected[] = {
        "sparks",          "--sdk",           "C:/Sdk",       "--project",
        "D:/Games/EdGame", "--target",        "EdGameEditor", "--configuration",
        "Development",     "--cancel-signal", "stdin"};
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

// 새 프로젝트 만들기는 템플릿과 이름, 위치를 넘긴다(43.4.3절 6). 프로젝트 폴더와 구성은 보지
// 않는다.
TEST(ProjectRebuild_NewProjectArguments) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    const ProjectRebuildRequest request{
        .tool = TestRequest.tool,
        .sdkRoot = "C:/Sdk",
        .projectName = "MyProject",
        .command = ProjectToolCommand::NewProject,
        .templateDirectory = "C:/Sdk/Templates/Game/Foundation",
        .destination = "D:/Games",
    };
    // 빈 칸이 있으면 시작하지 않는다.
    ProjectRebuildRequest incomplete = request;
    incomplete.templateDirectory = {};
    CHECK(rebuild.Start(incomplete).Error() == ErrorCode::InvalidArgument);
    incomplete = request;
    incomplete.destination = {};
    CHECK(rebuild.Start(incomplete).Error() == ErrorCode::InvalidArgument);
    incomplete = request;
    incomplete.structuredOutput = true;
    CHECK(rebuild.Start(incomplete).Error() == ErrorCode::InvalidArgument);
    CHECK(process.starts == 0);

    REQUIRE(rebuild.Start(request));
    CHECK(rebuild.Command() == ProjectToolCommand::NewProject);
    const StringView expected[] = {"new-project",
                                   "--sdk",
                                   "C:/Sdk",
                                   "--template",
                                   "C:/Sdk/Templates/Game/Foundation",
                                   "--name",
                                   "MyProject",
                                   "--destination",
                                   "D:/Games",
                                   "--projectfiles",
                                   "off",
                                   "--cancel-signal",
                                   "stdin"};
    constexpr usize ExpectedCount = sizeof(expected) / sizeof(expected[0]);
    REQUIRE(process.argumentCount == ExpectedCount);
    for (usize index = 0; index < ExpectedCount; ++index) {
        CHECK(process.argumentViews[index] == expected[index]);
    }
}

TEST(ProjectRebuild_GeneratesTheProjectFiles) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    const ProjectRebuildRequest request{
        .tool = "C:/Sdk/Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe",
        .sdkRoot = "C:/Sdk",
        .projectDirectory = "D:/Games/MyProject",
        .projectName = "MyProject",
        .command = ProjectToolCommand::ProjectFiles,
    };
    ProjectRebuildRequest incomplete = request;
    incomplete.projectDirectory = {};
    CHECK(rebuild.Start(incomplete).Error() == ErrorCode::InvalidArgument);
    incomplete = request;
    incomplete.structuredOutput = true;
    CHECK(rebuild.Start(incomplete).Error() == ErrorCode::InvalidArgument);

    REQUIRE(rebuild.Start(request));
    const StringView expected[] = {"projectfiles",       "--sdk",           "C:/Sdk", "--project",
                                   "D:/Games/MyProject", "--cancel-signal", "stdin"};
    constexpr usize ExpectedCount = sizeof(expected) / sizeof(expected[0]);
    REQUIRE(process.argumentCount == ExpectedCount);
    for (usize index = 0; index < ExpectedCount; ++index) {
        CHECK(process.argumentViews[index] == expected[index]);
    }
}

// 구조 출력(`--format json`)과 은퇴 목록(`--retire-ids` 한 인자 — 쉼표로 잇는다, 32.119절
// c1-D1)이 고정 인자 뒤에 온다. 구조 모드의 줄은 로그에 없고 listener와 LastLine에만 있다(c1-D2).
TEST(ProjectRebuild_StructuredOutputAndRetireIds) {
    SparksTestLogs logs;
    REQUIRE(logs.Start());
    LogInstallScope installed(logs.logs);
    FakeBuildProcess process;
    process.resetOnStart = true;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    ProjectRebuildRequest request = TestRequest;
    request.command = ProjectToolCommand::Sparks;
    request.log = &SparksTestLog;
    request.structuredOutput = true;
    REQUIRE(rebuild.Start(request));
    REQUIRE(process.argumentCount == ProjectRebuild::CommandArgumentCount + 2);
    CHECK(process.argumentViews[ProjectRebuild::CommandArgumentCount] == "--format");
    CHECK(process.argumentViews[ProjectRebuild::CommandArgumentCount + 1] == "json");
    const uint32 startLogs = logs.Count();
    CHECK(startLogs == 1);

    process.Push("{\"kind\":\"progress\",\"stage\":\"load\",\"done\":0,\"total\":0}\n");
    process.Push("{\"kind\":\"result\",\"command\":\"build\",\"diagnostics\":0}\n");
    process.Exit(0);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);
    REQUIRE(listener.lineCount == 2);
    CHECK(Contains(listener.Line(1), "\"result\""));
    REQUIRE(rebuild.LastLineCount() == 2);
    CHECK(rebuild.LastLine(0) == listener.Line(0));
    // 줄 둘은 로그에 없고 끝 결과 한 줄만 더해진다.
    CHECK(logs.Count() == startLogs + 1);

    const StringView retire[] = {"field:Game/Hero.Health", "type:Game/Old"};
    request.retireIds = retire;
    REQUIRE(rebuild.Start(request));
    REQUIRE(process.argumentCount == ProjectRebuild::CommandArgumentCount + 4);
    CHECK(process.argumentViews[ProjectRebuild::CommandArgumentCount + 2] == "--retire-ids");
    CHECK(process.argumentViews[ProjectRebuild::CommandArgumentCount + 3] ==
          "field:Game/Hero.Health,type:Game/Old");
    CHECK(rebuild.ArgumentCountUsed() == ProjectRebuild::ArgumentCapacity);
    process.Exit(0);
    rebuild.Pump(listener);

    // 은퇴만(글 모드)이면 `--format` 없이 은퇴 쌍만 온다.
    request.structuredOutput = false;
    REQUIRE(rebuild.Start(request));
    REQUIRE(process.argumentCount == ProjectRebuild::CommandArgumentCount + 2);
    CHECK(process.argumentViews[ProjectRebuild::CommandArgumentCount] == "--retire-ids");
    process.Push("text line\n");
    process.Exit(0);
    rebuild.Pump(listener);
    // 글 모드의 줄은 로그에 남는다(시작·줄·끝).
    CHECK(logs.Count() == startLogs + 1 + 2 + 3);
}

// 은퇴 항목 검사(32.119절 c1-D1): 상한 16은 되고 17은 CapacityExceeded, 빈 항목·쉼표·`:` 없음·
// Game 명령은 InvalidArgument, 긴 항목은 CapacityExceeded다. 거부는 상태를 그대로 둔다.
TEST(ProjectRebuild_RetireIdsAreChecked) {
    FakeBuildProcess process;
    process.resetOnStart = true;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    ProjectRebuildRequest request = TestRequest;
    request.command = ProjectToolCommand::Sparks;
    request.structuredOutput = true;

    StringView many[MaxRetireIdsPerCompile + 1];
    for (StringView& entry : many) {
        entry = "field:Game/Hero.Health";
    }

    request.retireIds = Span<const StringView>(many, MaxRetireIdsPerCompile);
    REQUIRE(rebuild.Start(request));
    process.Exit(0);
    rebuild.Pump(listener);
    REQUIRE(rebuild.State() == ProjectRebuildState::Succeeded);

    request.retireIds = Span<const StringView>(many, MaxRetireIdsPerCompile + 1);
    CHECK(rebuild.Start(request).Error() == ErrorCode::CapacityExceeded);
    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);

    const StringView wrong[] = {"",       "field:A,field:B", "fieldGameHero", "thing:Game/X",
                                "field:", ":Game/X"};
    for (const StringView entry : wrong) {
        const StringView one[] = {entry};
        request.retireIds = one;
        CHECK(rebuild.Start(request).Error() == ErrorCode::InvalidArgument);
    }

    const StringView good[] = {"field:Game/Hero.Health"};
    ProjectRebuildRequest game = TestRequest;
    game.retireIds = good;
    CHECK(rebuild.Start(game).Error() == ErrorCode::InvalidArgument);

    constexpr StringView LongPrefix = "field:";
    char longText[MaxRetireIdBytes + 1];
    for (usize index = 0; index < sizeof(longText); ++index) {
        longText[index] = index < LongPrefix.ByteCount() ? LongPrefix.Data()[index] : 'x';
    }

    const StringView longEntry[] = {StringView(longText, sizeof(longText))};
    request.retireIds = longEntry;
    CHECK(rebuild.Start(request).Error() == ErrorCode::CapacityExceeded);
    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);
    CHECK(process.starts == 1);
}

// 구조 출력의 줄 한도는 MaxStructuredLineBytes다(32.120절 S1): 4 KiB를 넘는 줄도 잘리지 않고
// listener에 온다. 마지막 줄 고리는 앞 MaxLineBytes만 담는다. 글 모드는 4 KiB에서 자른다.
TEST(ProjectRebuild_StructuredLinesAreLonger) {
    class LengthListener final : public ProjectRebuildListener {
    public:
        void OnOutputLine(StringView line, bool truncated) noexcept override {
            bytes = line.ByteCount();
            cut = truncated;
        }

        void OnFinished(const ProjectRebuild&) noexcept override {
        }

        usize bytes = 0;
        bool cut = false;
    };

    constexpr usize LongLineBytes = ProjectRebuild::MaxLineBytes + 1000;
    static char longLine[LongLineBytes + 1];
    for (usize index = 0; index < LongLineBytes; ++index) {
        longLine[index] = 'x';
    }

    longLine[LongLineBytes] = '\n';
    FakeBuildProcess process;
    process.resetOnStart = true;
    ProjectRebuild rebuild(process);
    LengthListener listener;
    ProjectRebuildRequest request = TestRequest;
    request.command = ProjectToolCommand::Sparks;
    request.structuredOutput = true;
    REQUIRE(rebuild.Start(request));
    process.Push(StringView(longLine, LongLineBytes + 1));
    process.Exit(0);
    rebuild.Pump(listener);
    CHECK(listener.bytes == LongLineBytes);
    CHECK(!listener.cut);
    REQUIRE(rebuild.LastLineCount() == 1);
    CHECK(rebuild.LastLine(0).ByteCount() == ProjectRebuild::MaxLineBytes);

    request.structuredOutput = false;
    REQUIRE(rebuild.Start(request));
    process.Push(StringView(longLine, LongLineBytes + 1));
    process.Exit(0);
    rebuild.Pump(listener);
    CHECK(listener.bytes == ProjectRebuild::MaxLineBytes);
    CHECK(listener.cut);
}

// 구조 모드도 줄 상한(MaxStructuredLineBytes)을 넘으면 잘라 잘림 표시와 함께 보낸다(ScriptRuntime
// 32.121절 N2 — 셸이 목록을 incomplete로 두는 근거). 남은 byte는 다음 줄이 아니라 버려진다.
TEST(ProjectRebuild_StructuredLinesAreCutAtTheLimit) {
    class CutListener final : public ProjectRebuildListener {
    public:
        void OnOutputLine(StringView line, bool truncated) noexcept override {
            ++lines;
            bytes = line.ByteCount();
            cut = truncated;
        }

        void OnFinished(const ProjectRebuild&) noexcept override {
            ++finished;
        }

        usize lines = 0;
        usize bytes = 0;
        bool cut = false;
        usize finished = 0;
    };

    constexpr usize TooLongBytes = ProjectRebuild::MaxStructuredLineBytes + 1000;
    // 한 Pump는 MaxReadBytesPerPump까지 읽는다 — 끝날 때까지 몇 번 돈다.
    constexpr usize MaxPumps = 8;
    static char tooLong[TooLongBytes + 1];
    for (usize index = 0; index < TooLongBytes; ++index) {
        tooLong[index] = 'y';
    }

    tooLong[TooLongBytes] = '\n';
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    CutListener listener;
    ProjectRebuildRequest request = TestRequest;
    request.command = ProjectToolCommand::Sparks;
    request.structuredOutput = true;
    REQUIRE(rebuild.Start(request));
    process.Push(StringView(tooLong, TooLongBytes + 1));
    process.ended = true;
    process.Exit(0);
    for (usize pump = 0; pump < MaxPumps && rebuild.State() == ProjectRebuildState::Running;
         ++pump) {
        rebuild.Pump(listener);
    }

    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);
    CHECK(listener.finished == 1);
    CHECK(listener.lines == 1);
    CHECK(listener.bytes == ProjectRebuild::MaxStructuredLineBytes);
    CHECK(listener.cut);
    REQUIRE(rebuild.LastLineCount() == 1);
    CHECK(rebuild.LastLine(0).ByteCount() == ProjectRebuild::MaxLineBytes);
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

// 취소는 러너에 정상 취소를 알리고(입력 닫기) 죽이지 않는다(ScriptRuntime 32.122절 M1). 러너가
// 끝날 때까지 Running이고, 그 사이 출력도 받는다. 끝나면 Cancelled다.
TEST(ProjectRebuild_CancelSignalsStopAndWaitsForTheRunner) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    CHECK(!rebuild.CancelRequested());
    process.Push("compiling\n");
    rebuild.Pump(listener);
    rebuild.Cancel();
    rebuild.Cancel();
    CHECK(rebuild.CancelRequested());
    CHECK(process.stopRequests == 1);
    CHECK(process.terminates == 0);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Running);
    process.Push("ROCKS-BUILD-CANCELLED: Build cancelled before successful completion.\n");
    process.Exit(project_build_test::StopExitCode);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Cancelled);
    CHECK(listener.finishedState == ProjectRebuildState::Cancelled);
    CHECK(listener.lineCount == 2);
    CHECK(rebuild.FailureText().IsEmpty());

    // 끝난 뒤 Cancel은 할 일이 없다.
    rebuild.Cancel();
    CHECK(process.stopRequests == 1);
    CHECK(process.terminates == 0);
}

// 늦은 취소: 러너가 일을 마친 뒤 신호를 봐 종료 0이면 성공이다(32.123절 N1). 실패 종료는 취소다.
TEST(ProjectRebuild_CompletionBeatsLateCancel) {
    FakeBuildProcess process;
    process.resetOnStart = true;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    rebuild.Cancel();
    process.Exit(0);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Succeeded);
    CHECK(listener.finishedState == ProjectRebuildState::Succeeded);

    REQUIRE(rebuild.Start(TestRequest));
    rebuild.Cancel();
    process.Exit(1);
    rebuild.Pump(listener);
    CHECK(rebuild.State() == ProjectRebuildState::Cancelled);
    CHECK(rebuild.FailureText().IsEmpty());
}

// WaitToFinish는 조각마다 출력을 읽고 기다린다. 끝나면 OnFinished까지 보내고, 끝나지 않으면 조각
// 수만큼 기다린 뒤 Running으로 돌아온다(32.122절 M1).
TEST(ProjectRebuild_WaitToFinishPumpsUntilTheEnd) {
    FakeBuildProcess process;
    ProjectRebuild rebuild(process);
    RecordingListener listener;
    REQUIRE(rebuild.Start(TestRequest));
    rebuild.Cancel();
    process.Push("still writing\n");
    process.exitAfterWaits = 3;
    rebuild.WaitToFinish(listener, 1000);
    CHECK(rebuild.State() == ProjectRebuildState::Cancelled);
    CHECK(listener.finishedCount == 1);
    CHECK(listener.lineCount == 1);
    CHECK(process.waits == 3);
    CHECK(process.waitedMilliseconds == 3 * ProjectRebuild::WaitSliceMilliseconds);
    CHECK(process.terminates == 0);

    // 끝나지 않는 러너: 조각 수만큼 기다리고 Running 그대로다.
    process.resetOnStart = true;
    REQUIRE(rebuild.Start(TestRequest));
    rebuild.Cancel();
    rebuild.WaitToFinish(listener, 4 * ProjectRebuild::WaitSliceMilliseconds);
    CHECK(rebuild.State() == ProjectRebuildState::Running);
    CHECK(process.waits == 4);
    CHECK(listener.finishedCount == 1);

    // 이미 끝난 실행은 기다리지 않는다.
    process.Exit(project_build_test::StopExitCode);
    rebuild.Pump(listener);
    REQUIRE(rebuild.State() == ProjectRebuildState::Cancelled);
    rebuild.WaitToFinish(listener, 1000);
    CHECK(process.waits == 4);
    CHECK(listener.finishedCount == 2);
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
