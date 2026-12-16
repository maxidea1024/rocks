#include "../../EditorBackend/Tests/FakeProjectBuildProcess.h"
#include "../../EditorBackend/Tests/SparksScanTestProject.h"
#include "../Private/Shell/ShellCommandSets.h"
#include "../Private/Shell/ShellSparksCommands.h"
#include "../Private/Shell/ShellSparksMessageLog.h"
#include "../Private/Shell/ShellSparksSave.h"

#include <cstdio>
#include <cstring>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Platform/DirectoryWatch.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>
#include <TestSupport/Test.h>

// Sparks 저장 compile 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D2·f-D3, 32.97절
// EI6f2b): 감시 없이(Manual) 사건을 NoteChange로, 시각을 Tick(now)로 직접 넣고 가짜 도구 process로
// compile 시작·끝을 본다. 원천 훑기는 임시 프로젝트 폴더다. 구조 출력·진행 작업·사용자 취소·Compile
// Sparks Scripts 명령(36-EI6f4.ko.md 32.121절 EI6f4c2)은 가짜 process에 JSON 줄을 넣고 로그·진행
// hub·메뉴 등록부로 본다.
namespace shell_sparks_save_tests_file {

using namespace rocks;
using namespace rocks::editor;
using project_build_test::FakeBuildProcess;
using sparks_scan_test::SparksScanProject;

namespace {

// 수정 시각이다: 원천, 그보다 늦은 목록, 이른 목록.
constexpr int64 SaveSourceTicks = 638000001500000000;
constexpr int64 SaveNewerTicks = 638000001600000000;
constexpr int64 SaveOlderTicks = 638000001400000000;
constexpr StringView SaveProjectName = "Cave";
constexpr StringView SaveConfiguration = "Debug";
constexpr StringView SaveTool = "Sdk/Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe";
constexpr StringView SaveSdkRoot = "Sdk";
// 조용한 시간보다 짧은 간격과 긴 간격이다(초).
constexpr double SaveShortWait = 0.1;
constexpr double SaveLongWait = 0.5;

// 프로젝트 기준 목록 상대 경로(SparksProgramFile과 같은 철자)다.
bool SaveProgramRelative(char (&out)[256]) noexcept {
    const int count = snprintf(
        out, sizeof(out), "out/%.*s-caveeditor-debug/Sparks/Program.sparkprogram.json",
        static_cast<int>(SparksHostPlatformName.ByteCount()), SparksHostPlatformName.Data());
    return count > 0 && static_cast<usize>(count) < sizeof(out);
}

ShellTryoutScripts SaveMaterial(const SparksScanProject& project) noexcept {
    return {.projectDirectory = project.Root(),
            .projectName = SaveProjectName,
            .configuration = SaveConfiguration};
}

// 패키지 하나·원천 하나와 목록(programTicks — 0이면 목록 없음)을 둔 프로젝트를 채운다.
bool FillSaveProject(const SparksScanProject& project, int64 programTicks) noexcept {
    if (!project.made ||
        !project.Write("Scripts/Game/SparksPackage.json5", SaveSourceTicks, "{}") ||
        !project.Write("Scripts/Game/Main.spark", SaveSourceTicks, "fn main")) {
        return false;
    }

    if (programTicks == 0) {
        return true;
    }

    char relative[256];
    return SaveProgramRelative(relative) && project.Write(relative, programTicks, "{}");
}

platform::DirectoryChange SaveChange(platform::DirectoryChangeKind kind,
                                     platform::DirectoryEntryKind entry, const char* path,
                                     const char* oldPath = "") noexcept {
    platform::DirectoryChange change;
    change.kind = kind;
    change.entry = entry;
    change.path = path;
    change.pathBytes = StringView(path).ByteCount();
    change.oldPath = oldPath;
    change.oldPathBytes = StringView(oldPath).ByteCount();
    return change;
}

platform::DirectoryChange SaveSourceModified() noexcept {
    return SaveChange(platform::DirectoryChangeKind::Modified, platform::DirectoryEntryKind::File,
                      "Scripts/Game/Main.spark");
}

// 시험 하나의 재료다(가짜 process는 Start마다 앞 실행을 비우고, 정상 취소(입력 닫기)를 받으면 곧
// 끝난다 — ScriptRuntime 32.122절 M1).
struct SaveScene {
    explicit SaveScene(const char* tag) noexcept
        : project(tag), save(allocator, process, SaveMaterial(project), SaveTool, SaveSdkRoot) {
        process.resetOnStart = true;
        process.exitOnStop = true;
    }

    SystemAllocator allocator;
    SparksScanProject project;
    FakeBuildProcess process;
    ShellSparksSave save;
};

// 구조 출력 시험의 줄이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.121절 c2-D1 — 러너 JSON
// Lines, 끝 개행 포함).
constexpr StringView SaveFullDiagnostic =
    R"({"kind":"diagnostic","code":"S1005","name":"data-id-lost","path":"C:/P/Pkg/Game.rocksids.json","line":3,"column":5,"endLine":3,"endColumn":20,"message":"stable ID is lost","actions":[{"kind":"retireId","entry":"field:Game/Hero.Health"}]})"
    "\n";
constexpr StringView SaveBareDiagnostic =
    R"({"kind":"diagnostic","code":"S1108","path":"C:/P/Pkg/lower.spark","message":"module path is lower case"})"
    "\n";
constexpr StringView SaveFailedTwo =
    R"({"kind":"result","command":"build","diagnostics":2,"modules":3,"exit":1,"written":0})"
    "\n";
constexpr StringView SaveFailedOne =
    R"({"kind":"result","command":"build","diagnostics":1,"modules":3,"exit":1,"written":0})"
    "\n";
constexpr StringView SaveWarningLog = R"({"kind":"log","level":"warning","message":"careful"})"
                                      "\n";
constexpr StringView SaveProgressLoad = R"({"kind":"progress","stage":"load","done":0,"total":2})"
                                        "\n";
constexpr StringView SaveProgressCompile =
    R"({"kind":"progress","stage":"compile","done":0,"total":2})"
    "\n";
constexpr StringView SaveProgressIssue = R"({"kind":"progress","stage":"issue","done":0,"total":1})"
                                         "\n";
constexpr StringView SaveProgressWrite = R"({"kind":"progress","stage":"write","done":1,"total":3})"
                                         "\n";
constexpr StringView SaveProgressWriteUnknown =
    R"({"kind":"progress","stage":"write","done":1,"total":0})"
    "\n";
constexpr StringView SaveGarbageLine = "not json\n";
// Output Log에 남는 진단 글이다(AppendSparksDiagnosticText 모양).
constexpr StringView SaveFullDiagnosticText =
    "C:/P/Pkg/Game.rocksids.json:3:5: error S1005: stable ID is lost";
constexpr StringView SaveBareDiagnosticText =
    "C:/P/Pkg/lower.spark: error S1108: module path is lower case";
// 잘린 줄 시험의 끝까지 읽는 Tick 상한이다(한 Pump는 MaxReadBytesPerPump까지).
// 명령 설명(켜진 툴팁)의 시험 글이다(셸 명령 셋의 설명과 같은 글).
constexpr TextLiteral SaveCommandDescription =
    Loc("Test.Sparks.CompileDescription", "Compiles the project's Sparks scripts now");
constexpr usize SaveMaxPumpTicks = 8;
// 기록해 두는 로그 메시지 수와 메시지 하나의 앞 byte 수다.
constexpr usize SaveMaxLogMessages = 24;
constexpr usize SaveLogMessageBytes = 160;

// LogSparksSave 기록을 모은다(메시지는 앞 SaveLogMessageBytes만 사본으로).
class SaveLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != LogSparksSave.Name()) {
            return Result<void>::Success();
        }

        errors += event.level == LogLevel::Error ? 1u : 0u;
        warnings += event.level == LogLevel::Warning ? 1u : 0u;
        if (count < SaveMaxLogMessages) {
            const usize bytes = event.message.ByteCount() < SaveLogMessageBytes
                                    ? event.message.ByteCount()
                                    : SaveLogMessageBytes;
            memcpy(messages[count], event.message.Data(), bytes);
            messageBytes[count] = bytes;
            levels[count] = event.level;
            ++count;
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    // 그 수준·글(앞부분이 같으면)의 기록이 있는지다.
    bool Has(LogLevel level, StringView start) const noexcept {
        for (usize index = 0; index < count; ++index) {
            const StringView message(messages[index], messageBytes[index]);
            const StringView prefix = start.ByteCount() <= SaveLogMessageBytes
                                          ? start
                                          : StringView(start.Data(), SaveLogMessageBytes);
            if (levels[index] == level &&
                message.StartsWith(prefix, StringComparison::CaseSensitive)) {
                return true;
            }
        }

        return false;
    }

    // 어느 기록이 글 조각을 품는지다.
    bool AnyContains(StringView piece) const noexcept {
        for (usize index = 0; index < count; ++index) {
            if (StringView(messages[index], messageBytes[index]).Contains(piece)) {
                return true;
            }
        }

        return false;
    }

    char messages[SaveMaxLogMessages][SaveLogMessageBytes]{};
    usize messageBytes[SaveMaxLogMessages]{};
    LogLevel levels[SaveMaxLogMessages]{};
    usize count = 0;
    uint32 errors = 0;
    uint32 warnings = 0;
};

// 시험 하나 동안 설치하는 수동 로그 시스템이다.
struct SaveLogs {
    SaveLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    const SaveLogSink& Pumped() noexcept {
        (void)logs.Pump();
        return sink;
    }

    SystemAllocator allocator;
    SaveLogSink sink;
    LogSystem logs;
    bool started = false;
};

// 시험 동안 진행 hub를 켜고 스냅샷을 당긴다(셸이 켜는 hub와 같다).
struct SaveProgressHub {
    explicit SaveProgressHub(Allocator& allocator) noexcept : snapshot(allocator) {
        initialized = ProgressHub::Get().Initialize(allocator, {}).IsOk();
        ready = initialized && Pull();
    }

    ~SaveProgressHub() noexcept {
        if (initialized) {
            ProgressHub::Get().Shutdown();
        }
    }

    SaveProgressHub(const SaveProgressHub&) = delete;
    SaveProgressHub& operator=(const SaveProgressHub&) = delete;

    bool Pull() noexcept {
        return ProgressHub::Get().Snapshot(snapshot, cursor).IsOk();
    }

    // 살아 있는 최상위 작업이다(없으면 nullptr).
    const ProgressTaskView* Live() const noexcept {
        for (const ProgressTaskView& task : snapshot.tasks) {
            if (task.parent == NoProgressTask) {
                return &task;
            }
        }

        return nullptr;
    }

    // 마지막으로 당긴 사건 중 처음 End다(없으면 nullptr).
    const ProgressEvent* FirstEnd() const noexcept {
        for (const ProgressEvent& event : snapshot.events) {
            if (event.kind == ProgressEventKind::End) {
                return &event;
            }
        }

        return nullptr;
    }

    ProgressSnapshot snapshot;
    uint64 cursor = 0;
    bool initialized = false;
    bool ready = false;
};

// 문구를 원문 문맥으로 해석해 기대 글과 비교한다.
bool SaveShowsAs(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

// 지금 compile 인자에 `--format json`이 있는지다.
bool SaveHasStructuredArgument(const ProjectRebuild& compile) noexcept {
    for (usize index = 0; index + 1 < compile.ArgumentCountUsed(); ++index) {
        if (compile.Argument(index) == "--format" && compile.Argument(index + 1) == "json") {
            return true;
        }
    }

    return false;
}

// 감시 없는 저장 compile을 켜고 첫 Tick을 돈다(원천은 목록보다 오래되지 않았다 — 시작 compile
// 없음).
bool StartSaveScene(SaveScene& scene) noexcept {
    if (!FillSaveProject(scene.project, SaveNewerTicks) ||
        !scene.save.Start(SparksSaveMode::Manual)) {
        return false;
    }

    scene.save.Tick(0.0);
    return scene.process.starts == 0;
}

// 메뉴 outline에 이름 붙은 항목이 있는지다.
bool SaveOutlineHas(MenuRegistry& menus, Allocator& allocator, StringView menu,
                    MenuOutlineKind kind, StringView name) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!menus.Outline(menu, outline)) {
        return false;
    }

    for (const MenuOutlineItem& item : outline) {
        if (item.kind == kind && item.name == name) {
            return true;
        }
    }

    return false;
}

} // namespace

// 구조 출력(32.121절 c2-D1): 저장 compile은 `--format json`으로 돌고, 진단 줄은 목록과 Output Log
// 진단 글(Error)로, log 줄은 그 수준으로 간다. 원문 JSON은 로그에 없다. build result 수와 받은 수가
// 같으면 목록은 온전하다.
TEST(ShellSparksSave_StructuredOutputFillsDiagnostics) {
    SaveLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    SaveScene scene("save-structured");
    REQUIRE(StartSaveScene(scene));
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 1);
    CHECK(SaveHasStructuredArgument(scene.save.Compile()));
    CHECK(scene.save.Diagnostics().IsCompiling());

    scene.process.Push(SaveFullDiagnostic);
    scene.process.Push(SaveProgressLoad);
    scene.process.Push(SaveWarningLog);
    scene.process.Push(SaveBareDiagnostic);
    scene.process.Push(SaveFailedTwo);
    scene.process.Exit(1);
    scene.save.Tick(1.0);
    CHECK(scene.save.CompileCount() == 1);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Failed);
    const SparksDiagnosticList& list = scene.save.Diagnostics();
    CHECK(!list.IsCompiling());
    CHECK(!list.IsIncomplete());
    REQUIRE(list.Diagnostics().Size() == 2);
    CHECK(list.Diagnostics()[0].code.View() == "S1005");
    CHECK(list.Diagnostics()[0].retireEntry.View() == "field:Game/Hero.Health");
    CHECK(list.Diagnostics()[1].code.View() == "S1108");

    const SaveLogSink& sink = logs.Pumped();
    CHECK(sink.Has(LogLevel::Error, SaveFullDiagnosticText));
    CHECK(sink.Has(LogLevel::Error, SaveBareDiagnosticText));
    CHECK(sink.Has(LogLevel::Warning, "careful"));
    // 진단 둘과 ProjectRebuild의 종료 코드 실패 한 줄이다.
    CHECK(sink.errors == 3);
    CHECK(!sink.AnyContains("\"kind\""));
}

// Message Log의 Sparks listing(37-EI6f4d.ko.md d3-D4): 진단 하나가 Error 메시지 하나이고, 위치는
// span이 있으면 줄·열이다. Copy 글은 Output Log 줄과 같다. Version은 목록의 Version이다.
TEST(ShellSparksMessageLog_ListsDiagnostics) {
    SystemAllocator allocator;
    SaveLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    SaveScene scene("save-message-log");
    REQUIRE(StartSaveScene(scene));
    ShellSparksMessageLog listing(scene.save.Diagnostics());
    CHECK(SaveShowsAs(ShellSparksMessageLog::DisplayName(), "Sparks"));
    CHECK(listing.Count() == 0);
    CHECK(!listing.StatusText().IsValid());

    scene.save.CompileScripts();
    CHECK(SaveShowsAs(listing.StatusText(), "Compiling Sparks scripts..."));
    const uint64 compiling = listing.Version();
    scene.process.Push(SaveFullDiagnostic);
    scene.process.Push(SaveBareDiagnostic);
    scene.process.Push(SaveFailedTwo);
    scene.process.Exit(1);
    scene.save.Tick(1.0);
    CHECK(listing.Version() != compiling);
    CHECK(listing.Version() == scene.save.Diagnostics().Version());
    CHECK(!listing.StatusText().IsValid());
    REQUIRE(listing.Count() == 2);

    const MessageLogMessageView full = listing.At(0);
    CHECK(full.severity == MessageLogSeverity::Error);
    CHECK(full.code == "S1005");
    CHECK(full.text == "stable ID is lost");
    CHECK(full.location.path == "C:/P/Pkg/Game.rocksids.json");
    CHECK(full.location.line == 3);
    CHECK(full.location.column == 5);
    const MessageLogMessageView bare = listing.At(1);
    CHECK(bare.code == "S1108");
    CHECK(bare.location.HasPath());
    CHECK(bare.location.line == 0);
    CHECK(bare.location.column == 0);

    StringBuilder<256> copied(allocator);
    REQUIRE(listing.AppendCopyText(0, copied));
    CHECK(copied.View() == SaveFullDiagnosticText);
    copied.Clear();
    REQUIRE(listing.AppendCopyText(1, copied));
    CHECK(copied.View() == SaveBareDiagnosticText);
}

// 빠진 진단이 있으면 상태 글이 Output Log를 가리킨다(d3-D4). 다음 완전한 compile이 지운다.
TEST(ShellSparksMessageLog_IncompleteStatus) {
    SystemAllocator allocator;
    SparksDiagnosticList list(allocator);
    ShellSparksMessageLog listing(list);
    list.BeginCompile();
    CHECK(SaveShowsAs(listing.StatusText(), "Compiling Sparks scripts..."));
    list.MarkIncomplete();
    list.Commit();
    CHECK(SaveShowsAs(listing.StatusText(), "Some diagnostics are missing; see the Output Log"));
    list.BeginCompile();
    list.Commit();
    CHECK(!listing.StatusText().IsValid());
}

// 해석할 수 없는 줄·잘린 줄·수 불일치(c2-D1): Error(잘림·해석 실패)나 Warning(수 불일치)을 남기고
// 목록은 incomplete다. 받은 진단은 그대로 든다.
TEST(ShellSparksSave_UnreadableLinesMarkIncomplete) {
    SaveLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    SaveScene scene("save-unreadable");
    REQUIRE(StartSaveScene(scene));

    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 1);
    scene.process.Push(SaveBareDiagnostic);
    scene.process.Push(SaveGarbageLine);
    scene.process.Push(SaveFailedOne);
    scene.process.Exit(1);
    scene.save.Tick(1.0);
    CHECK(scene.save.Diagnostics().IsIncomplete());
    CHECK(scene.save.Diagnostics().Diagnostics().Size() == 1);
    CHECK(logs.Pumped().Has(LogLevel::Error, "Unreadable Sparks compile output: not json"));

    // build result가 둘이라는데 하나만 왔다.
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 2);
    scene.process.Push(SaveBareDiagnostic);
    scene.process.Push(SaveFailedTwo);
    scene.process.Exit(1);
    scene.save.Tick(2.0);
    CHECK(scene.save.Diagnostics().IsIncomplete());
    CHECK(scene.save.Diagnostics().Diagnostics().Size() == 1);
    CHECK(logs.Pumped().Has(LogLevel::Warning,
                            "The Sparks compile reported 2 diagnostics but 1 arrived"));

    // 온전한 compile은 표시를 내린다.
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 3);
    scene.process.Push(SaveBareDiagnostic);
    scene.process.Push(SaveFailedOne);
    scene.process.Exit(1);
    scene.save.Tick(3.0);
    CHECK(!scene.save.Diagnostics().IsIncomplete());

    // 줄 상한을 넘은 줄은 해석하지 않는다.
    constexpr usize CutBytes = ProjectRebuild::MaxStructuredLineBytes + 100;
    static char tooLong[CutBytes + 1];
    for (usize index = 0; index < CutBytes; ++index) {
        tooLong[index] = 'z';
    }

    tooLong[CutBytes] = '\n';
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 4);
    scene.process.Push(StringView(tooLong, CutBytes + 1));
    scene.process.Push(SaveBareDiagnostic);
    scene.process.Push(SaveFailedOne);
    scene.process.Exit(1);
    for (usize tick = 0; tick < SaveMaxPumpTicks && !scene.save.IsToolIdle(); ++tick) {
        scene.save.Tick(4.0);
    }

    CHECK(scene.save.CompileCount() == 4);
    CHECK(scene.save.Diagnostics().IsIncomplete());
    CHECK(scene.save.Diagnostics().Diagnostics().Size() == 1);
    CHECK(logs.Pumped().Has(LogLevel::Error,
                            "A Sparks compile output line was cut at 65536 bytes: zzz"));
}

// 끝 규칙(32.121절 N1): 취소와 build result 없는 실패는 앞 목록을 두고, result 없는 성공(패키지
// 없음)은 빈 목록을 확정한다.
TEST(ShellSparksSave_FinishKeepsOrReplacesList) {
    SaveScene scene("save-finish");
    REQUIRE(StartSaveScene(scene));
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 1);
    scene.process.Push(SaveBareDiagnostic);
    scene.process.Push(SaveFailedOne);
    scene.process.Exit(1);
    scene.save.Tick(1.0);
    REQUIRE(scene.save.Diagnostics().Diagnostics().Size() == 1);

    // 취소한 compile(받은 진단이 있어도)은 앞 목록을 둔다.
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 2);
    scene.process.Push(SaveFullDiagnostic);
    scene.save.Tick(2.0);
    scene.save.HoldForRebuild();
    scene.save.Tick(2.1);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Cancelled);
    CHECK(!scene.save.Diagnostics().IsCompiling());
    REQUIRE(scene.save.Diagnostics().Diagnostics().Size() == 1);
    CHECK(scene.save.Diagnostics().Diagnostics()[0].code.View() == "S1108");

    // build result 없는 실패(러너 오류)도 앞 목록을 둔다.
    scene.save.ReleaseRebuild();
    scene.save.Tick(3.0);
    REQUIRE(scene.process.starts == 3);
    scene.process.Exit(1);
    scene.save.Tick(3.1);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Failed);
    CHECK(scene.save.Diagnostics().Diagnostics().Size() == 1);

    // result 없는 성공은 빈 목록이다.
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 4);
    scene.process.Exit(0);
    scene.save.Tick(4.0);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Succeeded);
    CHECK(scene.save.Diagnostics().Diagnostics().IsEmpty());
    CHECK(!scene.save.Diagnostics().IsIncomplete());
}

// 진행 작업(c2-D2): compile 하나가 Background 작업 하나이고, 부제는 단계를 따른다. 끝은 실패면
// 사유(진단 수)와 Failed, 성공이면 Succeeded다.
TEST(ShellSparksSave_ProgressTask) {
    SystemAllocator allocator;
    SaveProgressHub hub(allocator);
    REQUIRE(hub.ready);
    SaveScene scene("save-progress");
    REQUIRE(StartSaveScene(scene));
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 1);
    REQUIRE(hub.Pull());
    const ProgressTaskView* live = hub.Live();
    REQUIRE(live != nullptr);
    CHECK(SaveShowsAs(live->title, "Compiling Sparks scripts"));
    CHECK(live->presentation == ProgressPresentation::Background);

    const struct {
        StringView line;
        StringView shown;
    } stages[] = {
        {SaveProgressLoad, "Loading"},         {SaveProgressCompile, "Compiling"},
        {SaveProgressIssue, "Issuing IDs"},    {SaveProgressWrite, "Writing 1/3"},
        {SaveProgressWriteUnknown, "Writing"},
    };
    double now = 1.0;
    for (const auto& stage : stages) {
        scene.process.Push(stage.line);
        scene.save.Tick(now);
        now += SaveShortWait;
        REQUIRE(hub.Pull());
        live = hub.Live();
        REQUIRE(live != nullptr);
        CHECK(SaveShowsAs(live->taskMessage, stage.shown));
    }

    scene.process.Push(SaveFullDiagnostic);
    scene.process.Push(SaveBareDiagnostic);
    scene.process.Push(SaveFailedTwo);
    scene.process.Exit(1);
    scene.save.Tick(now);
    REQUIRE(hub.Pull());
    CHECK(hub.Live() == nullptr);
    const ProgressEvent* ended = hub.FirstEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Failed);
    CHECK(SaveShowsAs(ended->detail, "Errors: 2"));
    // 진단과 함께 실패한 마지막 작업만 Show Message Log를 단다(37-EI6f4d.ko.md d3-D3).
    const ProgressTaskId failedTask = ended->id;
    CHECK(scene.save.LastTaskId() == failedTask);
    CHECK(scene.save.FailedWithDiagnostics(failedTask));
    CHECK(!scene.save.FailedWithDiagnostics(failedTask + 1));
    CHECK(!scene.save.FailedWithDiagnostics(NoProgressTask));

    // build result 없이 실패한 compile은 앞 목록을 두지만 그 목록으로 안내하지 않는다(d3 리뷰 S2).
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 2);
    scene.process.Exit(1);
    now += SaveShortWait;
    scene.save.Tick(now);
    REQUIRE(hub.Pull());
    ended = hub.FirstEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Failed);
    CHECK(ended->id != failedTask);
    CHECK(scene.save.LastTaskId() == ended->id);
    CHECK(scene.save.Diagnostics().Diagnostics().Size() == 2);
    CHECK(!scene.save.FailedWithDiagnostics(ended->id));
    CHECK(!scene.save.FailedWithDiagnostics(failedTask));

    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 3);
    scene.process.Exit(0);
    scene.save.Tick(now + SaveShortWait);
    REQUIRE(hub.Pull());
    ended = hub.FirstEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Succeeded);
    CHECK(!scene.save.FailedWithDiagnostics(failedTask));
    CHECK(!scene.save.FailedWithDiagnostics(scene.save.LastTaskId()));
}

// 사용자 취소(c2-D3): 진행 작업 Cancel은 compile을 취소하고 변경 표시를 남기되 조용한 시간이 지나도
// 자동 compile을 하지 않는다. 새 변경 표시(저장 사건)나 CompileNow(Play)가 멈춤을 푼다. 확인 표시
// (Overflow)는 풀지 않는다(32.122절 S1). 취소는 도구를 죽이지 않고, 러너가 끝날 때까지 다음
// compile이 시작하지 않는다(32.122절 M1).
TEST(ShellSparksSave_UserCancelSuspendsAutoCompile) {
    SystemAllocator allocator;
    SaveProgressHub hub(allocator);
    REQUIRE(hub.ready);
    SaveScene scene("save-user-cancel");
    scene.process.exitOnStop = false;
    REQUIRE(StartSaveScene(scene));
    (void)scene.save.NoteChange(SaveSourceModified(), 1.0);
    scene.save.Tick(1.0 + SaveLongWait);
    REQUIRE(scene.process.starts == 1);
    REQUIRE(hub.Pull());
    const ProgressTaskView* live = hub.Live();
    REQUIRE(live != nullptr);
    REQUIRE(ProgressHub::Get().RequestCancel(live->id));

    scene.save.Tick(2.0);
    CHECK(scene.process.stopRequests == 1);
    CHECK(scene.process.terminates == 0);
    CHECK(!scene.save.IsToolIdle());
    scene.process.Push("ROCKS-BUILD-CANCELLED: Build cancelled before successful completion.\n");
    scene.process.Exit(project_build_test::StopExitCode);
    scene.save.Tick(2.1);
    CHECK(scene.save.IsToolIdle());
    CHECK(scene.process.starts == 1);
    CHECK(scene.save.CompileCount() == 1);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Cancelled);
    CHECK(scene.save.IsAutoCompileSuspended());
    CHECK(scene.save.IsDirty());
    CHECK(!scene.save.KnowsSources());
    REQUIRE(hub.Pull());
    const ProgressEvent* ended = hub.FirstEnd();
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Cancelled);
    scene.save.Tick(5.0);
    CHECK(scene.process.starts == 1);

    // 확인 표시(감시 넘침)는 멈춤을 풀지 않는다(32.122절 S1).
    (void)scene.save.NoteChange(SaveChange(platform::DirectoryChangeKind::Overflow,
                                           platform::DirectoryEntryKind::Unknown, ""),
                                5.5);
    CHECK(scene.save.IsAutoCompileSuspended());
    scene.save.Tick(5.5 + SaveLongWait);
    CHECK(scene.process.starts == 1);

    // 새 저장 사건은 멈춤을 풀고 조용한 시간 뒤 돈다.
    (void)scene.save.NoteChange(SaveSourceModified(), 6.0);
    CHECK(!scene.save.IsAutoCompileSuspended());
    scene.save.Tick(6.0 + SaveLongWait);
    REQUIRE(scene.process.starts == 2);
    scene.process.Exit(0);
    scene.save.Tick(7.0);
    CHECK(!scene.save.IsDirty());

    // 다시 취소하고, Play 대기(CompileNow)가 바로 compile한다.
    (void)scene.save.NoteChange(SaveSourceModified(), 8.0);
    scene.save.Tick(8.0 + SaveLongWait);
    REQUIRE(scene.process.starts == 3);
    REQUIRE(hub.Pull());
    live = hub.Live();
    REQUIRE(live != nullptr);
    REQUIRE(ProgressHub::Get().RequestCancel(live->id));
    scene.save.Tick(9.0);
    CHECK(scene.save.IsAutoCompileSuspended());
    // 러너가 끝나기 전의 CompileNow는 멈춤만 풀고 시작하지 않는다(겹치지 않는다 — 32.122절 M1).
    scene.save.CompileNow();
    CHECK(!scene.save.IsAutoCompileSuspended());
    CHECK(scene.process.starts == 3);
    scene.process.Exit(project_build_test::StopExitCode);
    scene.save.Tick(9.1);
    CHECK(scene.process.starts == 3);
    scene.save.CompileNow();
    CHECK(scene.process.starts == 4);
}

// 수동 compile(c2-D4): 조용한 시간 없이 바로 돌고, 원천이 기준과 같아도 돈다. compile 중이면 끝난
// 뒤 조용한 시간을 지나 한 번 더 돈다. 꺼졌으면 할 일이 없다.
TEST(ShellSparksSave_CompileScriptsRunsNow) {
    SaveScene scene("save-command");
    REQUIRE(StartSaveScene(scene));
    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 1);
    scene.process.Exit(0);
    scene.save.Tick(0.1);
    CHECK(scene.save.KnowsSources());

    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 2);
    scene.process.Exit(0);
    scene.save.Tick(1.0);

    scene.save.CompileScripts();
    REQUIRE(scene.process.starts == 3);
    scene.save.CompileScripts();
    CHECK(scene.process.starts == 3);
    scene.process.Exit(0);
    scene.save.Tick(1.1);
    CHECK(scene.save.CompileCount() == 3);
    CHECK(scene.process.starts == 3);
    scene.save.Tick(1.0 + SaveLongWait);
    CHECK(scene.process.starts == 4);

    SaveScene off("save-command-off");
    REQUIRE(FillSaveProject(off.project, SaveNewerTicks));
    REQUIRE(off.save.Start(SparksSaveMode::Off));
    off.save.CompileScripts();
    off.save.Tick(SaveLongWait);
    CHECK(off.process.starts == 0);
}

// 꺼진 사유(c2-D4)와 그 툴팁 글이다.
TEST(ShellSparksSave_OffReasons) {
    {
        SaveScene scene("save-reason-on");
        CHECK(scene.save.OffReason() == SparksSaveOffReason::Off);
        REQUIRE(StartSaveScene(scene));
        CHECK(scene.save.OffReason() == SparksSaveOffReason::None);
        (void)scene.save.NoteChange(SaveChange(platform::DirectoryChangeKind::RootRemoved,
                                               platform::DirectoryEntryKind::Unknown, ""),
                                    1.0);
        CHECK(scene.save.OffReason() == SparksSaveOffReason::FolderRemoved);
    }

    {
        SaveScene scene("save-reason-off");
        REQUIRE(scene.save.Start(SparksSaveMode::Off));
        CHECK(scene.save.OffReason() == SparksSaveOffReason::Off);
    }

    SystemAllocator allocator;
    SparksScanProject project("save-reason-tool");
    REQUIRE(FillSaveProject(project, 0));
    FakeBuildProcess process;
    ShellSparksSave noTool(allocator, process, SaveMaterial(project), StringView(), StringView(),
                           ErrorCode::NotFound);
    REQUIRE(noTool.Start(SparksSaveMode::Manual));
    CHECK(noTool.OffReason() == SparksSaveOffReason::NoTool);
    ShellSparksSave noProject(allocator, process, ShellTryoutScripts{}, SaveTool, SaveSdkRoot);
    REQUIRE(noProject.Start(SparksSaveMode::Manual));
    CHECK(noProject.OffReason() == SparksSaveOffReason::NoProject);

    const Text description(SaveCommandDescription);
    CHECK(SaveShowsAs(SparksCompileToolTip(SparksSaveOffReason::None, description),
                      "Compiles the project's Sparks scripts now"));
    CHECK(SaveShowsAs(SparksCompileToolTip(SparksSaveOffReason::Off, description),
                      "Sparks scripts are not compiled in this session"));
    CHECK(SaveShowsAs(SparksCompileToolTip(SparksSaveOffReason::NoProject, description),
                      "Sparks scripts need a project folder"));
    CHECK(SaveShowsAs(SparksCompileToolTip(SparksSaveOffReason::NoTool, description),
                      "The SDK build tool was not found, so Sparks scripts cannot be compiled"));
    CHECK(SaveShowsAs(SparksCompileToolTip(SparksSaveOffReason::NotWatched, description),
                      "The project folder could not be watched; see the Output Log"));
    CHECK(SaveShowsAs(SparksCompileToolTip(SparksSaveOffReason::FolderRemoved, description),
                      "The project folder was removed"));
}

// 명령과 항목(c2-D4): 명령 셋의 Ctrl+Alt+F11 명령 목록이 compile을 바로 시작하고, Tools ›
// Programming과 상태 표시줄 Compile 묶음에 항목이 있다. 저장 compile이 꺼지면 Refresh가 항목을 다시
// 달고 명령은 꺼진다.
TEST(ShellSparksCommands_CommandAndEntries) {
    SystemAllocator allocator;
    EditorCommands commands(allocator);
    ShellCommandSets sets(allocator);
    REQUIRE(sets.Register(commands));
    MenuRegistry menus(allocator);
    auto shellOwner = menus.CreateOwner("ShellSparksCommandsTest");
    REQUIRE(shellOwner);
    REQUIRE(menus.RegisterMenu(shellOwner.Value(), ShellToolsMenuName));
    REQUIRE(menus.RegisterMenu(shellOwner.Value(), ShellStatusBarToolBarName,
                               {.kind = MenuKind::ToolBar}));
    SaveScene scene("save-commands");
    REQUIRE(StartSaveScene(scene));

    {
        ShellSparksCommands sparksCommands(allocator, menus, scene.save);
        auto early = sparksCommands.Register();
        CHECK(!early && early.Error() == ErrorCode::NotReady);
        REQUIRE(sparksCommands.Initialize(sets.Sparks(), commands.Bindings()));
        REQUIRE(sparksCommands.Register());
        auto twice = sparksCommands.Register();
        CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);
        CHECK(sparksCommands.IsRegisteredEnabled());
        CHECK(SaveOutlineHas(menus, allocator, ShellToolsMenuName, MenuOutlineKind::Entry,
                             ShellCompileScriptsEntry));
        CHECK(SaveOutlineHas(menus, allocator, ShellStatusBarToolBarName, MenuOutlineKind::Section,
                             ShellStatusBarCompileSection));
        CHECK(SaveOutlineHas(menus, allocator, ShellStatusBarToolBarName, MenuOutlineKind::Entry,
                             ShellCompileScriptsEntry));

        const ui::CommandInfo* info = sets.Sparks().Find(SparksCompileScriptsCommand);
        REQUIRE(info != nullptr);
        CHECK(commands.Bindings().Chords(*info).primary == SparksCompileScriptsChord);
        const SharedPtr<const ui::CommandList> list = sparksCommands.CommandList();
        REQUIRE(list);
        CHECK(list->IsEnabled(SparksCompileScriptsCommand));
        CHECK(list->Execute(SparksCompileScriptsCommand));
        CHECK(scene.process.starts == 1);
        scene.process.Exit(0);
        scene.save.Tick(1.0);

        // 바뀐 것이 없으면 다시 달지 않는다.
        const uint64 revision = menus.Revision();
        sparksCommands.Refresh();
        CHECK(menus.Revision() == revision);

        (void)scene.save.NoteChange(SaveChange(platform::DirectoryChangeKind::RootRemoved,
                                               platform::DirectoryEntryKind::Unknown, ""),
                                    2.0);
        sparksCommands.Refresh();
        CHECK(menus.Revision() != revision);
        CHECK(!sparksCommands.IsRegisteredEnabled());
        CHECK(!list->IsEnabled(SparksCompileScriptsCommand));
        CHECK(!list->Execute(SparksCompileScriptsCommand));
        CHECK(scene.process.starts == 1);
        CHECK(SaveOutlineHas(menus, allocator, ShellToolsMenuName, MenuOutlineKind::Entry,
                             ShellCompileScriptsEntry));
    }

    // 소유자를 놓으면 항목이 빠진다.
    CHECK(!SaveOutlineHas(menus, allocator, ShellToolsMenuName, MenuOutlineKind::Entry,
                          ShellCompileScriptsEntry));
    sets.Reset();
}

// 원천 변경은 조용한 시간 뒤 compile 하나를 시작한다(연달은 변경은 마지막 뒤 한 번). 끝나면 수와
// 결과가 남는다. 감시가 아는 원천 상태(KnowsSources·LastScan)는 dirty 동안 쓰지 않는다.
TEST(ShellSparksSave_ChangeStartsCompileAfterQuiet) {
    SaveScene scene("save-quiet");
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    CHECK(scene.save.IsEnabled());
    CHECK(!scene.save.IsWatching());
    scene.save.Tick(0.0);
    CHECK(scene.process.starts == 0);
    CHECK(scene.save.KnowsSources());
    CHECK(scene.save.LastScan().packages == 1);
    CHECK(scene.save.LastScan().sources == 1);

    CHECK(scene.save.NoteChange(SaveSourceModified(), 1.0) == SparksSaveMark::Change);
    CHECK(!scene.save.KnowsSources());
    scene.save.Tick(1.0 + SaveShortWait);
    CHECK(scene.process.starts == 0);
    // 연달은 변경은 조용한 시간을 다시 센다.
    CHECK(scene.save.NoteChange(SaveSourceModified(), 1.2) == SparksSaveMark::Change);
    scene.save.Tick(1.2 + SaveShortWait);
    CHECK(scene.process.starts == 0);
    scene.save.Tick(1.2 + SaveLongWait);
    REQUIRE(scene.process.starts == 1);
    CHECK(scene.save.Compile().Command() == ProjectToolCommand::Sparks);
    CHECK(scene.save.Compile().Argument(0) == "sparks");
    CHECK(scene.process.Tool() == SaveTool);
    CHECK(!scene.save.IsToolIdle());
    CHECK(scene.save.IsDirty());

    scene.process.Exit(0);
    scene.save.Tick(2.0);
    CHECK(scene.save.CompileCount() == 1);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Succeeded);
    CHECK(scene.process.starts == 1);
    CHECK(!scene.save.IsDirty());
    CHECK(scene.save.KnowsSources());

    // 실패도 끝난 compile이다(알림은 EI6f2c).
    CHECK(scene.save.NoteChange(SaveSourceModified(), 3.0) == SparksSaveMark::Change);
    scene.save.Tick(3.0 + SaveLongWait);
    REQUIRE(scene.process.starts == 2);
    scene.process.Exit(1);
    scene.save.Tick(4.0);
    CHECK(scene.save.CompileCount() == 2);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Failed);
}

// compile 중 변경은 한 칸 대기다: 끝난 뒤 한 번 더 돈다.
TEST(ShellSparksSave_ChangeDuringCompileRunsAgain) {
    SaveScene scene("save-again");
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    (void)scene.save.NoteChange(SaveSourceModified(), 1.0);
    scene.save.Tick(1.0 + SaveLongWait);
    REQUIRE(scene.process.starts == 1);

    (void)scene.save.NoteChange(SaveSourceModified(), 1.6);
    (void)scene.save.NoteChange(SaveSourceModified(), 1.7);
    scene.save.Tick(2.5);
    CHECK(scene.process.starts == 1);
    scene.process.Exit(0);
    // 끝을 거둔 Tick이 조용한 시간이 지난 대기를 바로 시작한다.
    scene.save.Tick(2.6);
    CHECK(scene.save.CompileCount() == 1);
    CHECK(scene.process.starts == 2);
    scene.process.Exit(0);
    scene.save.Tick(2.7);
    CHECK(scene.save.CompileCount() == 2);
    scene.save.Tick(3.5);
    CHECK(scene.process.starts == 2);
    CHECK(!scene.save.IsDirty());
}

// 사건 규칙(32.97절 b-D4): 빠지는 경로·원천 아닌 파일·폴더 자신의 Modified는 무시, 원천 이름(새
// 경로·이전 경로)·폴더 만들기·이름 바꾸기는 변경, Overflow는 확인이다. 폴더인지 모르는 지움은 원천
// 폴더나 그 조상일 때만 확인이다(32.98절 c-D8 — 대소문자 무시, 경로 성분 단위).
TEST(ShellSparksSave_EventRules) {
    SaveScene scene("save-rules");
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    using Kind = platform::DirectoryChangeKind;
    using Entry = platform::DirectoryEntryKind;
    const auto mark = [&](Kind kind, Entry entry, const char* path,
                          const char* oldPath = "") noexcept {
        return scene.save.NoteChange(SaveChange(kind, entry, path, oldPath), 1.0);
    };

    CHECK(mark(Kind::Modified, Entry::File, "out/windows-caveeditor-debug/Sparks/X.spark") ==
          SparksSaveMark::None);
    CHECK(mark(Kind::Added, Entry::File, "Saved/A.spark") == SparksSaveMark::None);
    CHECK(mark(Kind::Added, Entry::File, "Intermediate/Sparks/B.spark") == SparksSaveMark::None);
    CHECK(mark(Kind::Modified, Entry::File, ".git/C.spark") == SparksSaveMark::None);
    CHECK(mark(Kind::Modified, Entry::File, "Scripts/.cache/D.spark") == SparksSaveMark::None);
    CHECK(mark(Kind::Removed, Entry::Unknown, "out/windows-caveeditor-debug") ==
          SparksSaveMark::None);
    CHECK(mark(Kind::Modified, Entry::File, "Content/Hero.png") == SparksSaveMark::None);
    CHECK(mark(Kind::Added, Entry::File, "Content/Hero.png") == SparksSaveMark::None);
    CHECK(mark(Kind::Modified, Entry::Directory, "Scripts/Game") == SparksSaveMark::None);

    CHECK(mark(Kind::Added, Entry::File, "Scripts/Game/New.spark") == SparksSaveMark::Change);
    CHECK(mark(Kind::Removed, Entry::Unknown, "Scripts/Game/Main.spark") == SparksSaveMark::Change);
    CHECK(mark(Kind::Added, Entry::File, "Scripts/Lib/SparksPackage.json5") ==
          SparksSaveMark::Change);
    // 원자 저장: 임시 파일을 원천 이름으로, 원천을 백업 이름으로.
    CHECK(mark(Kind::Renamed, Entry::File, "Scripts/Game/Main.spark", "Scripts/Game/Main.tmp") ==
          SparksSaveMark::Change);
    CHECK(mark(Kind::Renamed, Entry::File, "Scripts/Game/Main.bak", "Scripts/Game/Main.spark") ==
          SparksSaveMark::Change);
    CHECK(mark(Kind::Renamed, Entry::File, "Content/B.png", "Content/A.png") ==
          SparksSaveMark::None);
    // 폴더 사건 하나로 오는 폴더 옮기기·만들기·지우기.
    CHECK(mark(Kind::Renamed, Entry::Directory, "Scripts/New", "Scripts/Old") ==
          SparksSaveMark::Change);
    CHECK(mark(Kind::Added, Entry::Directory, "Scripts/Game2") == SparksSaveMark::Change);
    CHECK(mark(Kind::Removed, Entry::Directory, "Scripts/Gone") == SparksSaveMark::Change);
    CHECK(mark(Kind::Removed, Entry::Unknown, "Scripts/Gone") == SparksSaveMark::None);
    CHECK(mark(Kind::Removed, Entry::Unknown, "Content/Old.txt") == SparksSaveMark::None);
    CHECK(mark(Kind::Removed, Entry::Unknown, "Scripts/Ga") == SparksSaveMark::None);
    CHECK(mark(Kind::Removed, Entry::Unknown, "Scripts/Game") == SparksSaveMark::Verify);
    CHECK(mark(Kind::Removed, Entry::Unknown, "Scripts") == SparksSaveMark::Verify);
    CHECK(mark(Kind::Removed, Entry::Unknown, "scripts/GAME") == SparksSaveMark::Verify);
    // 빠지는 곳으로 옮긴 원천은 이전 경로가 변경이다.
    CHECK(mark(Kind::Renamed, Entry::File, "Saved/Main.spark", "Scripts/Game/Main.spark") ==
          SparksSaveMark::Change);

    CHECK(mark(Kind::Overflow, Entry::Unknown, "") == SparksSaveMark::Verify);
    CHECK(mark(Kind::Overflow, Entry::Unknown, "Scripts") == SparksSaveMark::Verify);
    CHECK(mark(Kind::Overflow, Entry::Unknown, "out/windows-caveeditor-debug") ==
          SparksSaveMark::None);
}

// 확인(Overflow·폴더인지 모르는 지움)은 원천을 훑어 기준과 같으면 compile하지 않는다. 다르면
// compile하고 새 기준이 된다.
TEST(ShellSparksSave_VerifyComparesFingerprint) {
    SaveScene scene("save-verify");
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    using Kind = platform::DirectoryChangeKind;
    using Entry = platform::DirectoryEntryKind;

    CHECK(scene.save.NoteChange(SaveChange(Kind::Overflow, Entry::Unknown, ""), 1.0) ==
          SparksSaveMark::Verify);
    CHECK(scene.save.IsDirty());
    scene.save.Tick(1.0 + SaveLongWait);
    CHECK(scene.process.starts == 0);
    CHECK(!scene.save.IsDirty());
    CHECK(scene.save.KnowsSources());

    // 크기만 바뀐 원천(시각 같음)은 다르다.
    REQUIRE(scene.project.Write("Scripts/Game/Main.spark", SaveSourceTicks, "fn main2"));
    CHECK(scene.save.NoteChange(SaveChange(Kind::Removed, Entry::Unknown, "Scripts"), 2.0) ==
          SparksSaveMark::Verify);
    scene.save.Tick(2.0 + SaveLongWait);
    REQUIRE(scene.process.starts == 1);
    scene.process.Exit(0);
    scene.save.Tick(3.0);

    // 새 기준과 같으면 다시 compile하지 않는다. 변경과 확인이 겹치면 변경이 이긴다.
    (void)scene.save.NoteChange(SaveChange(Kind::Overflow, Entry::Unknown, ""), 4.0);
    scene.save.Tick(4.0 + SaveLongWait);
    CHECK(scene.process.starts == 1);
    (void)scene.save.NoteChange(SaveChange(Kind::Overflow, Entry::Unknown, ""), 5.0);
    (void)scene.save.NoteChange(SaveSourceModified(), 5.0);
    scene.save.Tick(5.0 + SaveLongWait);
    CHECK(scene.process.starts == 2);
}

// RootRemoved는 저장 compile을 끈다: 뒤 사건은 무시하고 원천 상태를 모른다.
TEST(ShellSparksSave_RootRemovedStopsWatching) {
    SaveScene scene("save-root");
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    (void)scene.save.NoteChange(SaveSourceModified(), 1.0);
    CHECK(scene.save.NoteChange(SaveChange(platform::DirectoryChangeKind::RootRemoved,
                                           platform::DirectoryEntryKind::Unknown, ""),
                                1.1) == SparksSaveMark::None);
    CHECK(!scene.save.IsEnabled());
    CHECK(!scene.save.IsDirty());
    CHECK(!scene.save.KnowsSources());
    CHECK(scene.save.NoteChange(SaveSourceModified(), 1.2) == SparksSaveMark::None);
    scene.save.Tick(2.0);
    CHECK(scene.process.starts == 0);
}

// 다시 빌드 겹침(b-D7): 붙잡힌 동안 변경은 기다리고 놓으면 compile한다. compile 중 붙잡으면
// 취소하고(도구 종료를 본 뒤 idle) 변경 표시를 남겨 놓은 뒤 다시 돈다.
TEST(ShellSparksSave_RebuildHoldsAndCancels) {
    SaveScene scene("save-hold");
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    scene.save.HoldForRebuild();
    CHECK(scene.save.IsToolIdle());
    (void)scene.save.NoteChange(SaveSourceModified(), 1.0);
    scene.save.Tick(1.0 + SaveLongWait);
    CHECK(scene.process.starts == 0);
    scene.save.ReleaseRebuild();
    scene.save.Tick(1.6);
    REQUIRE(scene.process.starts == 1);

    scene.save.HoldForRebuild();
    CHECK(scene.process.stopRequests == 1);
    CHECK(scene.process.terminates == 0);
    CHECK(!scene.save.IsToolIdle());
    scene.save.Tick(1.7);
    CHECK(scene.save.IsToolIdle());
    CHECK(scene.save.CompileCount() == 1);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Cancelled);
    CHECK(scene.save.IsDirty());
    scene.save.Tick(1.6 + SaveLongWait);
    CHECK(scene.process.starts == 1);

    // 놓으면 다음 Tick이 남긴 표시로 다시 돈다.
    scene.save.ReleaseRebuild();
    scene.save.Tick(2.2);
    CHECK(scene.process.starts == 2);
}

// 훑기 실패(c-D8): 프로젝트 폴더를 잃은 변경도 compile한다(원인은 도구가 다시 알린다). 기준이
// 무효이므로 원천 상태를 모르고, 다음 확인은 어느 지움이든 훑어 compile한다.
TEST(ShellSparksSave_ScanFailureCompiles) {
    SaveScene scene("save-scan-failure");
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    REQUIRE(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), scene.project.root,
                                          scene.project.rootBytes));
    (void)scene.save.NoteChange(SaveSourceModified(), 1.0);
    scene.save.Tick(1.0 + SaveLongWait);
    REQUIRE(scene.process.starts == 1);
    scene.process.Exit(1);
    scene.save.Tick(2.0);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Failed);
    CHECK(!scene.save.KnowsSources());

    // 폴더를 되살리면 확인이 훑어 compile한다(기준이 무효 — 어느 지움이든 확인).
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    CHECK(scene.save.NoteChange(SaveChange(platform::DirectoryChangeKind::Removed,
                                           platform::DirectoryEntryKind::Unknown, "Content/Old"),
                                3.0) == SparksSaveMark::Verify);
    scene.save.Tick(3.0 + SaveLongWait);
    REQUIRE(scene.process.starts == 2);
    scene.process.Exit(0);
    scene.save.Tick(4.0);
    CHECK(scene.save.KnowsSources());
    CHECK(scene.save.NoteChange(SaveChange(platform::DirectoryChangeKind::Removed,
                                           platform::DirectoryEntryKind::Unknown, "Content/Old"),
                                5.0) == SparksSaveMark::None);
}

// Play 대기(32.98절 c-D5): CompileNow는 조용한 시간 없이 판정한다. 확인만이고 같으면 dirty가
// 풀린다. 붙잡혔거나 compile 중이면 할 일이 없다. 시작 판정 표시도 바로 compile한다.
TEST(ShellSparksSave_CompileNow) {
    SaveScene scene("save-now");
    REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    scene.save.Tick(1.0);
    scene.save.CompileNow();
    CHECK(scene.process.starts == 0);

    (void)scene.save.NoteChange(SaveChange(platform::DirectoryChangeKind::Overflow,
                                           platform::DirectoryEntryKind::Unknown, ""),
                                1.0);
    CHECK(scene.save.IsDirty());
    scene.save.CompileNow();
    CHECK(scene.process.starts == 0);
    CHECK(!scene.save.IsDirty());

    (void)scene.save.NoteChange(SaveSourceModified(), 1.0);
    scene.save.HoldForRebuild();
    scene.save.CompileNow();
    CHECK(scene.process.starts == 0);
    scene.save.ReleaseRebuild();
    scene.save.CompileNow();
    REQUIRE(scene.process.starts == 1);
    (void)scene.save.NoteChange(SaveSourceModified(), 1.0);
    scene.save.CompileNow();
    CHECK(scene.process.starts == 1);
    scene.process.Exit(0);
    scene.save.Tick(1.0);
    // 끝을 거둔 Tick은 조용한 시간 전이라 시작하지 않는다 — Play 대기는 바로 시작한다.
    CHECK(scene.process.starts == 1);
    scene.save.CompileNow();
    CHECK(scene.process.starts == 2);

    SaveScene stale("save-now-stale");
    REQUIRE(FillSaveProject(stale.project, 0));
    REQUIRE(stale.save.Start(SparksSaveMode::Manual));
    stale.save.CompileNow();
    CHECK(stale.process.starts == 1);
}

// 시작 판정(b-D2): 목록이 없거나 원천보다 이르면 첫 Tick 뒤 조용한 시간에 compile한다. 새 목록,
// Off, 도구 없음, 재료 없음은 하지 않는다.
TEST(ShellSparksSave_StartupStaleCompiles) {
    {
        SaveScene scene("save-start-none");
        REQUIRE(FillSaveProject(scene.project, 0));
        REQUIRE(scene.save.Start(SparksSaveMode::Manual));
        CHECK(scene.save.IsDirty());
        CHECK(!scene.save.KnowsSources());
        scene.save.Tick(0.0);
        CHECK(scene.process.starts == 0);
        scene.save.Tick(SaveLongWait);
        CHECK(scene.process.starts == 1);
    }

    {
        SaveScene scene("save-start-old");
        REQUIRE(FillSaveProject(scene.project, SaveOlderTicks));
        REQUIRE(scene.save.Start(SparksSaveMode::Manual));
        scene.save.Tick(0.0);
        scene.save.Tick(SaveLongWait);
        CHECK(scene.process.starts == 1);
    }

    {
        SaveScene scene("save-start-new");
        REQUIRE(FillSaveProject(scene.project, SaveNewerTicks));
        REQUIRE(scene.save.Start(SparksSaveMode::Manual));
        CHECK(!scene.save.IsDirty());
        scene.save.Tick(0.0);
        scene.save.Tick(SaveLongWait);
        CHECK(scene.process.starts == 0);
        auto again = scene.save.Start(SparksSaveMode::Manual);
        CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    }

    {
        SaveScene scene("save-start-off");
        REQUIRE(FillSaveProject(scene.project, 0));
        REQUIRE(scene.save.Start(SparksSaveMode::Off));
        CHECK(!scene.save.IsEnabled());
        CHECK(scene.save.NoteChange(SaveSourceModified(), 0.0) == SparksSaveMark::None);
        scene.save.Tick(SaveLongWait);
        CHECK(scene.process.starts == 0);
    }

    SystemAllocator allocator;
    SparksScanProject project("save-start-tool");
    REQUIRE(FillSaveProject(project, 0));
    FakeBuildProcess process;
    {
        ShellSparksSave noTool(allocator, process, SaveMaterial(project), StringView(),
                               StringView(), ErrorCode::NotFound);
        REQUIRE(noTool.Start(SparksSaveMode::Manual));
        CHECK(!noTool.IsEnabled());
        noTool.Tick(SaveLongWait);
    }

    {
        ShellSparksSave noMaterial(allocator, process, ShellTryoutScripts{}, SaveTool, SaveSdkRoot);
        REQUIRE(noMaterial.Start(SparksSaveMode::Manual));
        CHECK(!noMaterial.IsEnabled());
        noMaterial.Tick(SaveLongWait);
    }

    CHECK(process.starts == 0);
}

} // namespace shell_sparks_save_tests_file
