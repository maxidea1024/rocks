#include "SparksScanTestProject.h"

#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// Sparks 원천 훑기 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D1): 패키지·원천 수,
// 가장 늦은 수정 시각, 빼는 경로(점 폴더·최상위 out·Saved·Intermediate — 깊은 out은 빼지 않음),
// 없는 폴더·빈 경로, 경로 규칙(IsSparksExcludedPath)을 본다.
namespace sparks_source_scan_tests_file {

using namespace rocks;
using namespace rocks::editor;
using sparks_scan_test::SparksScanProject;

namespace {

// 수정 시각(FileTicksPerSecond 단위)이다: 안쪽 원천 셋과 그보다 늦은 빠지는 원천 하나.
constexpr int64 OlderTicks = 638000000000000000;
constexpr int64 PackageTicks = 638000000100000000;
constexpr int64 NewestTicks = 638000000200000000;
constexpr int64 ExcludedTicks = 638000000900000000;

} // namespace

TEST(SparksSourceScan_CountsSourcesOutsideExcludedFolders) {
    SparksScanProject project("count");
    REQUIRE(project.made);
    REQUIRE(project.Write("Scripts/Game/SparksPackage.json5", PackageTicks));
    REQUIRE(project.Write("Scripts/Game/Main.spark", OlderTicks));
    REQUIRE(project.Write("Scripts/Game/Sub/Extra.spark", NewestTicks));
    REQUIRE(project.Write("Scripts/Game/Notes.txt", ExcludedTicks));
    // 깊은 곳의 out 폴더는 빼지 않는다(최상위만 출력이다).
    REQUIRE(project.Write("Scripts/Game/out/Deep.spark", OlderTicks));
    // 빠지는 곳의 원천은 더 늦어도 세지 않는다.
    REQUIRE(project.Write(".git/Hidden.spark", ExcludedTicks));
    REQUIRE(project.Write("Scripts/.cache/Cached.spark", ExcludedTicks));
    REQUIRE(project.Write("out/windows-caveeditor-debug/Sparks/Built.spark", ExcludedTicks));
    REQUIRE(project.Write("Saved/Backup/SparksPackage.json5", ExcludedTicks));
    REQUIRE(project.Write("Intermediate/Sparks/Dictionary.spark", ExcludedTicks));

    SparksSourceScan scan;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), scan));
    CHECK(scan.packages == 1);
    CHECK(scan.sources == 3);
    CHECK(scan.newestModifiedTicks == NewestTicks);
}

TEST(SparksSourceScan_EmptyProjectAndErrors) {
    SparksScanProject project("empty");
    REQUIRE(project.made);
    SparksSourceScan scan;
    scan.packages = 7;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), scan));
    CHECK(scan.packages == 0);
    CHECK(scan.sources == 0);
    CHECK(scan.newestModifiedTicks == 0);

    auto empty = ScanSparksSources(platform::PhysicalFileSystem(), StringView(), scan);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    auto missing =
        ScanSparksSources(platform::PhysicalFileSystem(), "rocks-sparks-scan-missing-folder", scan);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(scan.packages == 0);
}

TEST(SparksSourceScan_ExcludedPathRules) {
    CHECK(IsSparksExcludedPath("out", true));
    CHECK(IsSparksExcludedPath("OUT/windows-cave-debug/Sparks/Program.sparkprogram.json", false));
    CHECK(IsSparksExcludedPath("Saved\\Autosave\\Main.spark", false));
    CHECK(IsSparksExcludedPath("Intermediate/Sparks", true));
    CHECK(IsSparksExcludedPath(".git/objects", true));
    CHECK(IsSparksExcludedPath("Scripts/.cache/Main.spark", false));
    CHECK(!IsSparksExcludedPath("out", false)); // 최상위 파일 이름 out은 폴더가 아니다
    CHECK(!IsSparksExcludedPath("Scripts/Game/Main.spark", false));
    CHECK(!IsSparksExcludedPath("Scripts/Game/out/Deep.spark", false));
    CHECK(!IsSparksExcludedPath("Scripts/.hidden.spark", false)); // 파일 이름의 점은 보지 않는다
    CHECK(!IsSparksExcludedPath("./Scripts/Main.spark", false));  // 한 글자 "."는 점 폴더가 아니다
}

} // namespace sparks_source_scan_tests_file
