#include "SparksScanTestProject.h"

#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// Sparks 원천 훑기 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D1): 패키지·원천 수,
// 가장 늦은 수정 시각, 빼는 경로(점 폴더·최상위 out·Saved·Intermediate — 깊은 out은 빼지 않음),
// 없는 폴더·빈 경로, 경로 규칙(IsSparksExcludedPath), 원천 이름(IsSparksSourceFileName),
// fingerprint (32.97절 b-D3 — 같은 원천 같음, 크기·시각·이름·빠지는 곳 밖 원천 더함에 다름, 빠지는
// 곳은 무관), 원천 폴더 알림(32.98절 c-D8)을 본다.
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
// 알림 받은 폴더 칸 수·폴더 경로 byte 칸이다.
constexpr usize ScanFolderSlots = 8;
constexpr usize ScanFolderBytes = 64;

// 원천 폴더 알림을 모은다.
struct ScanFolders {
    static void Record(StringView relative, void* context) noexcept {
        auto& self = *static_cast<ScanFolders*>(context);
        if (self.count >= ScanFolderSlots || relative.ByteCount() >= ScanFolderBytes) {
            self.overflow = true;
            return;
        }

        for (usize at = 0; at < relative.ByteCount(); ++at) {
            self.names[self.count][at] = relative.Data()[at];
        }

        self.bytes[self.count] = relative.ByteCount();
        ++self.count;
    }

    bool Has(StringView relative) const noexcept {
        for (usize index = 0; index < count; ++index) {
            if (StringView(names[index], bytes[index]) == relative) {
                return true;
            }
        }

        return false;
    }

    char names[ScanFolderSlots][ScanFolderBytes]{};
    usize bytes[ScanFolderSlots]{};
    usize count = 0;
    bool overflow = false;
};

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

    // 원천이 든 폴더마다 한 번(원천 없는 Scripts·빠지는 곳은 없음), 같은 결과다.
    ScanFolders folders;
    SparksSourceScan visited;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), visited,
                              &ScanFolders::Record, &folders));
    CHECK(visited.SameSources(scan));
    CHECK(!folders.overflow);
    CHECK(folders.count == 3);
    CHECK(folders.Has("Scripts/Game"));
    CHECK(folders.Has("Scripts/Game/Sub"));
    CHECK(folders.Has("Scripts/Game/out"));
    CHECK(!folders.Has("Scripts"));

    // 프로젝트 폴더 자신의 원천은 빈 상대 경로다.
    REQUIRE(project.Write("Root.spark", OlderTicks));
    ScanFolders rooted;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), visited,
                              &ScanFolders::Record, &rooted));
    CHECK(rooted.count == 4);
    CHECK(rooted.Has(""));
}

TEST(SparksSourceScan_FingerprintFollowsSources) {
    SparksScanProject project("fingerprint");
    REQUIRE(project.made);
    REQUIRE(project.Write("Scripts/Game/SparksPackage.json5", PackageTicks, "{}"));
    REQUIRE(project.Write("Scripts/Game/Main.spark", OlderTicks, "fn a"));
    SparksSourceScan first;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), first));
    CHECK(first.fingerprint != 0);

    // 같은 원천은 같은 fingerprint다. 빠지는 곳·원천 아닌 파일은 상관없다.
    REQUIRE(project.Write("out/windows-caveeditor-debug/Sparks/Built.spark", ExcludedTicks, "x"));
    REQUIRE(project.Write("Scripts/Game/Notes.txt", ExcludedTicks, "notes"));
    SparksSourceScan same;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), same));
    CHECK(same.SameSources(first));
    CHECK(same.fingerprint == first.fingerprint);

    // 크기가 바뀌면(시각 같음) 다르다.
    REQUIRE(project.Write("Scripts/Game/Main.spark", OlderTicks, "fn ab"));
    SparksSourceScan resized;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), resized));
    CHECK(!resized.SameSources(first));

    // 시각만 바뀌어도 다르다. 되돌리면 같다.
    REQUIRE(project.Write("Scripts/Game/Main.spark", NewestTicks, "fn a"));
    SparksSourceScan touched;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), touched));
    CHECK(!touched.SameSources(first));
    REQUIRE(project.Write("Scripts/Game/Main.spark", OlderTicks, "fn a"));
    SparksSourceScan restored;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), restored));
    CHECK(restored.SameSources(first));

    // 이름을 바꾸면(내용·시각 같음, 수는 그대로) 다르다.
    char from[256];
    const int fromCount = snprintf(from, sizeof(from), "%s/Scripts/Game/Main.spark", project.root);
    REQUIRE(fromCount > 0);
    REQUIRE(platform::PhysicalFileSystem().Delete(from, static_cast<usize>(fromCount)));
    REQUIRE(project.Write("Scripts/Game/Other.spark", OlderTicks, "fn a"));
    SparksSourceScan renamed;
    REQUIRE(ScanSparksSources(platform::PhysicalFileSystem(), project.Root(), renamed));
    CHECK(renamed.sources == first.sources);
    CHECK(!renamed.SameSources(first));
}

TEST(SparksSourceScan_SourceFileNames) {
    CHECK(IsSparksSourceFileName("SparksPackage.json5"));
    CHECK(IsSparksSourceFileName("sparkspackage.JSON5"));
    CHECK(IsSparksSourceFileName("Main.spark"));
    CHECK(!IsSparksSourceFileName(".spark"));
    CHECK(!IsSparksSourceFileName("Main.SPARK"));
    CHECK(!IsSparksSourceFileName("Main.Spark"));
    CHECK(!IsSparksSourceFileName("Main.sparkc"));
    CHECK(!IsSparksSourceFileName("SparksPackage.json"));
    CHECK(!IsSparksSourceFileName(""));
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
