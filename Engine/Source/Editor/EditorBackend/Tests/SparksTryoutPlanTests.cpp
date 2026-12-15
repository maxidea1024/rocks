#include "SparksScanTestProject.h"

#include <cstdio>

#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <EditorBackend/ProjectBuild/SparksTryoutPlan.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// Tryout Sparks 판정 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D1): 패키지 없음,
// 패키지 있고 목록 없음, 목록이 원천보다 오래됨·새로움, 훑기·경로 짓기 실패를 본다.
namespace sparks_tryout_plan_tests_file {

using namespace rocks;
using namespace rocks::editor;
using sparks_scan_test::SparksScanProject;

namespace {

// 수정 시각(FileTicksPerSecond 단위)이다: 원천, 그보다 이른 목록, 늦은 목록.
constexpr int64 SourceTicks = 638000000500000000;
constexpr int64 OlderProgramTicks = 638000000400000000;
constexpr int64 NewerProgramTicks = 638000000600000000;
// 시험 프로젝트 이름·구성이다.
constexpr StringView PlanProjectName = "Cave";
constexpr StringView PlanConfiguration = "Debug";

// 프로젝트 기준 목록 상대 경로를 out에 쓴다(SparksProgramFile과 같은 철자).
bool PlanProgramRelative(char (&out)[256]) noexcept {
    const int count = snprintf(
        out, sizeof(out), "out/%.*s-caveeditor-debug/Sparks/Program.sparkprogram.json",
        static_cast<int>(SparksHostPlatformName.ByteCount()), SparksHostPlatformName.Data());
    return count > 0 && static_cast<usize>(count) < sizeof(out);
}

Result<SparksTryoutState> PlanProject(const SparksScanProject& project,
                                      StringBuilderBase& programFile) noexcept {
    SparksTryoutStep failed = SparksTryoutStep::Scan;
    return PlanSparksTryout(platform::PhysicalFileSystem(), project.Root(), PlanProjectName,
                            PlanConfiguration, nullptr, programFile, failed);
}

} // namespace

TEST(SparksTryoutPlan_FollowsTheProgramAndSources) {
    SystemAllocator allocator;
    StringBuilder<512> programFile(allocator);
    StringBuilder<512> expected(allocator);
    char relative[256];
    REQUIRE(PlanProgramRelative(relative));

    // 패키지 없는 프로젝트는 목록 경로를 짓지 않는다.
    SparksScanProject project("plan");
    REQUIRE(project.made);
    programFile.Append("stale");
    auto none = PlanProject(project, programFile);
    REQUIRE(none);
    CHECK(none.Value() == SparksTryoutState::NoPackages);
    CHECK(programFile.View().IsEmpty());

    // 패키지가 있고 목록이 없다.
    REQUIRE(project.Write("Scripts/Game/SparksPackage.json5", SourceTicks));
    REQUIRE(project.Write("Scripts/Game/Main.spark", SourceTicks));
    REQUIRE(SparksProgramFile(project.Root(), PlanProjectName, PlanConfiguration, expected));
    auto missing = PlanProject(project, programFile);
    REQUIRE(missing);
    CHECK(missing.Value() == SparksTryoutState::NoProgram);
    CHECK(programFile.View() == expected.View());

    // 목록이 원천보다 이르다(Strata를 닫은 동안 바뀐 원천).
    REQUIRE(project.Write(relative, OlderProgramTicks));
    auto stale = PlanProject(project, programFile);
    REQUIRE(stale);
    CHECK(stale.Value() == SparksTryoutState::Stale);
    CHECK(programFile.View() == expected.View());

    // 원천보다 늦은 목록이다(같은 시각도 오래되지 않았다).
    REQUIRE(project.Write(relative, NewerProgramTicks));
    auto ready = PlanProject(project, programFile);
    REQUIRE(ready);
    CHECK(ready.Value() == SparksTryoutState::Ready);
    CHECK(programFile.View() == expected.View());
    REQUIRE(project.Write(relative, SourceTicks));
    auto same = PlanProject(project, programFile);
    REQUIRE(same);
    CHECK(same.Value() == SparksTryoutState::Ready);
}

TEST(SparksTryoutPlan_UsesKnownScan) {
    SystemAllocator allocator;
    StringBuilder<512> programFile(allocator);
    char relative[256];
    REQUIRE(PlanProgramRelative(relative));
    SparksScanProject project("plan-known");
    REQUIRE(project.made);
    REQUIRE(project.Write("Scripts/Game/SparksPackage.json5", SourceTicks));
    REQUIRE(project.Write(relative, NewerProgramTicks));

    // 알려진 상태를 쓰고 훑지 않는다(32.97절 b-D8): 패키지 없음이면 디스크에 있어도 NoPackages.
    SparksTryoutStep failed = SparksTryoutStep::Scan;
    SparksSourceScan known;
    auto none = PlanSparksTryout(platform::PhysicalFileSystem(), project.Root(), PlanProjectName,
                                 PlanConfiguration, &known, programFile, failed);
    REQUIRE(none);
    CHECK(none.Value() == SparksTryoutState::NoPackages);

    // 알려진 가장 늦은 원천이 목록보다 늦으면 Stale, 아니면 Ready다(목록 시각은 디스크에서 본다).
    known.packages = 1;
    known.newestModifiedTicks = NewerProgramTicks + 1;
    auto stale = PlanSparksTryout(platform::PhysicalFileSystem(), project.Root(), PlanProjectName,
                                  PlanConfiguration, &known, programFile, failed);
    REQUIRE(stale);
    CHECK(stale.Value() == SparksTryoutState::Stale);
    known.newestModifiedTicks = NewerProgramTicks;
    auto ready = PlanSparksTryout(platform::PhysicalFileSystem(), project.Root(), PlanProjectName,
                                  PlanConfiguration, &known, programFile, failed);
    REQUIRE(ready);
    CHECK(ready.Value() == SparksTryoutState::Ready);

    // 알려진 상태가 있으면 없는 폴더도 훑지 않는다(목록이 없어 NoProgram).
    auto missing =
        PlanSparksTryout(platform::PhysicalFileSystem(), "rocks-sparks-plan-missing",
                         PlanProjectName, PlanConfiguration, &known, programFile, failed);
    REQUIRE(missing);
    CHECK(missing.Value() == SparksTryoutState::NoProgram);
}

TEST(SparksTryoutPlan_ReportsScanAndPathErrors) {
    SystemAllocator allocator;
    StringBuilder<512> programFile(allocator);

    // 프로젝트 폴더가 없으면 훑기의 NotFound다.
    programFile.Append("stale");
    SparksTryoutStep failed = SparksTryoutStep::ProgramPath;
    auto missing =
        PlanSparksTryout(platform::PhysicalFileSystem(), "rocks-sparks-plan-missing",
                         PlanProjectName, PlanConfiguration, nullptr, programFile, failed);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(failed == SparksTryoutStep::Scan);
    CHECK(programFile.View().IsEmpty());

    // 패키지가 있어 경로를 지을 때 ASCII 밖 이름은 InvalidArgument다.
    SparksScanProject project("plan-name");
    REQUIRE(project.made);
    REQUIRE(project.Write("Scripts/SparksPackage.json5", SourceTicks));
    programFile.Append("stale");
    failed = SparksTryoutStep::Scan;
    auto badName = PlanSparksTryout(platform::PhysicalFileSystem(), project.Root(), "Cave\xC3\xA9",
                                    PlanConfiguration, nullptr, programFile, failed);
    CHECK(!badName && badName.Error() == ErrorCode::InvalidArgument);
    CHECK(failed == SparksTryoutStep::ProgramPath);
    CHECK(programFile.View().IsEmpty());
}

} // namespace sparks_tryout_plan_tests_file
