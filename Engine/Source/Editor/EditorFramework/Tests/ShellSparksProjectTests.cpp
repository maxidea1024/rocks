#include "../../EditorBackend/Tests/FakeProjectBuildProcess.h"
#include "../../EditorBackend/Tests/SparksScanTestProject.h"
#include "../Private/Shell/ShellOuterSubsystems.h"
#include "../Private/Shell/ShellSparksEditScripts.h"
#include "../Private/Shell/ShellSparksProject.h"
#include "../Private/Shell/ShellSparksSave.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>

// 셸의 SparksProject 시험이다(Docs/Design/LevelScript 11.10절 LS4c5): 저장 컴파일을 달기 전과 뗀
// 뒤의 꺼짐과 까닭, 폴더 찾기, 찾지 못한 까닭. 프로그램 변화를 나누는 것은
// ShellSparksEditScriptsTests가 진짜 session으로 본다.
namespace shell_sparks_project_tests_file {

using namespace rocks;
using namespace rocks::editor;
using project_build_test::FakeBuildProcess;
using sparks_scan_test::SparksScanProject;

namespace {

constexpr int64 SparksFileTicks = 638000000000000000;
constexpr StringView SparksTool = "Sdk/Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe";

struct SparksProjectScene {
    explicit SparksProjectScene(const char* tag) noexcept
        : project(tag), outer(allocator), editScripts(allocator, outer, notifications),
          sdk(allocator),
          scripts{
              .projectDirectory = project.Root(), .projectName = "Cave", .configuration = "Debug"},
          save(allocator, process, scripts, SparksTool, "Sdk"),
          sparks(allocator, scripts, editScripts) {
        process.resetOnStart = true;
        process.exitOnStop = true;
        REQUIRE(project.made);
        sdk.AppendFormat("{}/Sdk", project.Root());
        REQUIRE(sdk.Status());
    }

    bool WriteGameSchema() const noexcept {
        StringBuilder<128> file(allocator);
        file.AppendFormat("out/{}-caveeditor-debug/Metadata/Cave.sparkbind.json",
                          SparksHostPlatformName);
        return file.Status() && project.Write(file.CString(), SparksFileTicks);
    }

    bool SaysWhyOff(StringView expected) const noexcept {
        auto text = ResolveText(sparks.CompileOffReason(), TextContextSnapshot::Source());
        return text && text.Value().value.View() == expected;
    }

    mutable SystemAllocator allocator;
    SparksScanProject project;
    ShellOuterSubsystems outer;
    EditorNotifications notifications;
    ShellSparksEditScripts editScripts;
    FakeBuildProcess process;
    StringBuilder<256> sdk;
    ShellTryoutScripts scripts;
    ShellSparksSave save;
    ShellSparksProject sparks;
};

} // namespace

TEST(ShellSparksProject_AnswersWhileTheSaveCompileRuns) {
    SparksProjectScene scene("sparks-project");
    platform::FileSystem& files = platform::PhysicalFileSystem();
    Array<String> packages(scene.allocator);
    Array<String> schemas(scene.allocator);
    String problem(scene.allocator);
    CHECK(scene.sparks.Name() == "Cave");

    // 달기 전에는 꺼져 있다. 있는 원문은 그때도 찾는다.
    CHECK(!scene.sparks.IsCompileEnabled());
    CHECK(scene.SaysWhyOff("Sparks scripts are not compiled in this session"));
    CHECK(scene.sparks.FindSchemaFolders(files, schemas, problem).Error() == ErrorCode::NotReady);
    REQUIRE(scene.project.Write("Scripts/SparksPackage.json5", SparksFileTicks));
    auto early = scene.sparks.FindPackageFolders(files, packages, problem);
    REQUIRE(early);
    CHECK(early.Value());
    CHECK(packages.Size() == 1);

    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    scene.sparks.Connect(&scene.save, scene.sdk.View());
    CHECK(scene.sparks.IsCompileEnabled());
    CHECK(scene.sparks.CompileOffReason().IsEmpty());

    auto noSdk = scene.sparks.FindSchemaFolders(files, schemas, problem);
    REQUIRE(noSdk);
    CHECK(!noSdk.Value());
    CHECK(!problem.IsEmpty());

    REQUIRE(scene.project.Write(
        "Sdk/Configurations/Debug/Editor/Sparks/Schema/World.sparkbind.json", SparksFileTicks));
    REQUIRE(scene.WriteGameSchema());
    auto found = scene.sparks.FindSchemaFolders(files, schemas, problem);
    REQUIRE(found);
    CHECK(found.Value());
    CHECK(problem.IsEmpty());
    CHECK(schemas.Size() == 2);

    // SDK 안의 패키지는 프로젝트의 것이 아니다.
    REQUIRE(scene.project.Write("Sdk/Templates/SparksPackage.json5", SparksFileTicks));
    REQUIRE(scene.sparks.FindPackageFolders(files, packages, problem));
    CHECK(packages.Size() == 1);

    REQUIRE(scene.project.Write("SparksPackage.json5", SparksFileTicks));
    auto refused = scene.sparks.FindPackageFolders(files, packages, problem);
    REQUIRE(refused);
    CHECK(!refused.Value());
    CHECK(packages.IsEmpty());
    CHECK(problem.View().Contains("Sparks package", StringComparison::CaseSensitive));

    scene.sparks.Connect(nullptr, {});
    CHECK(!scene.sparks.IsCompileEnabled());
}

TEST(ShellSparksProject_FollowsTheSaveCompile) {
    SparksProjectScene scene("sparks-project-state");
    CHECK(scene.sparks.CompileState() == SparksCompileState::Off);
    REQUIRE(scene.save.Start(SparksSaveMode::Manual));
    scene.sparks.Connect(&scene.save, scene.sdk.View());
    CHECK(scene.sparks.CompileState() == SparksCompileState::Ready);

    // 도는 동안은 앞 결과와 상관없이 Ready고, 끝난 결과가 실패면 Failed다.
    scene.save.CompileScripts();
    REQUIRE(!scene.save.IsToolIdle());
    CHECK(scene.sparks.CompileState() == SparksCompileState::Ready);
    scene.process.Exit(1);
    scene.save.Tick(1.0);
    REQUIRE(scene.save.IsToolIdle());
    CHECK(scene.sparks.CompileState() == SparksCompileState::Failed);
    scene.save.Mark(SparksSaveMark::Change, 2.0);
    CHECK(scene.sparks.CompileState() == SparksCompileState::Ready);
    scene.sparks.Connect(nullptr, {});
}

TEST(ShellSparksProject_HasNoSourcesWithoutAProject) {
    SparksProjectScene scene("sparks-project-none");
    const ShellSparksProject none(scene.allocator, {}, scene.editScripts);
    Array<String> packages(scene.allocator);
    String problem(scene.allocator);
    CHECK(none.Name().IsEmpty());
    CHECK(!none.IsCompileEnabled());
    CHECK(none.FindPackageFolders(platform::PhysicalFileSystem(), packages, problem).Error() ==
          ErrorCode::NotReady);
}

TEST(ShellSparksProject_SaysWhyTheSaveCompileIsOff) {
    SparksProjectScene scene("sparks-project-off");
    REQUIRE(scene.save.Start(SparksSaveMode::Off));
    scene.sparks.Connect(&scene.save, scene.sdk.View());
    CHECK(!scene.sparks.IsCompileEnabled());
    CHECK(scene.SaysWhyOff("Sparks scripts are not compiled in this session"));

    ShellSparksSave noTool(scene.allocator, scene.process, scene.scripts, {}, {});
    REQUIRE(noTool.Start(SparksSaveMode::Watched));
    scene.sparks.Connect(&noTool, {});
    CHECK(!scene.sparks.IsCompileEnabled());
    CHECK(
        scene.SaysWhyOff("The SDK build tool was not found, so Sparks scripts cannot be compiled"));
    scene.sparks.Connect(nullptr, {});
}

} // namespace shell_sparks_project_tests_file
