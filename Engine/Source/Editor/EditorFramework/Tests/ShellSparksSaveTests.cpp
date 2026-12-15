#include "../../EditorBackend/Tests/FakeProjectBuildProcess.h"
#include "../../EditorBackend/Tests/SparksScanTestProject.h"
#include "../Private/Shell/ShellSparksSave.h"

#include <cstdio>

#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <Platform/DirectoryWatch.h>
#include <TestSupport/Test.h>

// Sparks 저장 compile 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D2·f-D3, 32.97절
// EI6f2b): 감시 없이(Manual) 사건을 NoteChange로, 시각을 Tick(now)로 직접 넣고 가짜 도구 process로
// compile 시작·끝을 본다. 원천 훑기는 임시 프로젝트 폴더다.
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

// 시험 하나의 재료다(가짜 process는 Start마다 앞 실행을 비운다).
struct SaveScene {
    explicit SaveScene(const char* tag) noexcept
        : project(tag), save(allocator, process, SaveMaterial(project), SaveTool, SaveSdkRoot) {
        process.resetOnStart = true;
    }

    SystemAllocator allocator;
    SparksScanProject project;
    FakeBuildProcess process;
    ShellSparksSave save;
};

} // namespace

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
    CHECK(scene.process.terminates == 1);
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
