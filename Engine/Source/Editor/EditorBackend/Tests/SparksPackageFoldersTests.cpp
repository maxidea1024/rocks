#include "SparksScanTestProject.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SparksPackageFolders.h>
#include <TestSupport/FileLink.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Sparks 패키지 폴더 찾기 시험이다(Docs/Design/LevelScript 11.10절 LS4c4): 빼는 폴더, 패키지 안의
// 패키지, 순서, 거부하는 프로젝트, 할당 실패. 규칙은 Rocks.Build SparksCompileRunnerTests와 같다.
namespace sparks_package_folders_tests_file {

using namespace rocks;
using namespace rocks::editor;
using sparks_scan_test::SparksScanProject;

namespace {

constexpr int64 PackageFileTicks = 638000000000000000;

bool IsFolder(const String& folder, StringView root, StringView relative,
              Allocator& allocator) noexcept {
    StringBuilder<256> expected(allocator);
    expected.AppendFormat("{}/{}", root, relative);
    return folder.View() == expected.View();
}

} // namespace

TEST(SparksPackageFolders_FindsWhatTheBuildToolFinds) {
    SparksScanProject project("folders");
    REQUIRE(project.made);
    constexpr const char* Files[] = {
        "Scripts/Ai/SparksPackage.json5",
        "Scripts/Ai/Nested/SparksPackage.json5",
        "Plugins/Weapons/Sparks/SparksPackage.json5",
        "Content/Ui/SparksPackage.json5",
        "Content/Intermediate/SparksPackage.json5",
        "Scripts/Loose/Main.spark",
        ".hidden/Pkg/SparksPackage.json5",
        "Scripts/.git/SparksPackage.json5",
        "out/Copy/SparksPackage.json5",
        "Saved/Copy/SparksPackage.json5",
        "Intermediate/Copy/SparksPackage.json5",
        "Sdk/Templates/SparksPackage.json5",
    };
    for (const char* file : Files) {
        REQUIRE(project.Write(file, PackageFileTicks));
    }

    SystemAllocator allocator;
    {
        Array<String> folders(allocator);
        String problem(allocator);
        StringBuilder<256> sdk(allocator);
        sdk.AppendFormat("{}\\sdk\\", project.Root()); // 구분자와 대소문자를 가리지 않는다
        auto found = FindSparksPackageFolders(platform::PhysicalFileSystem(), project.Root(),
                                              sdk.View(), folders, problem);
        REQUIRE(found);
        CHECK(found.Value());
        CHECK(problem.IsEmpty());
        constexpr StringView Expected[] = {"Content/Intermediate", "Content/Ui",
                                           "Plugins/Weapons/Sparks", "Scripts/Ai"};
        REQUIRE(folders.Size() == 4);
        for (usize at = 0; at < 4; ++at) {
            CHECK(IsFolder(folders[at], project.Root(), Expected[at], allocator));
        }

        // SDK 폴더를 주지 않으면 그것도 패키지다. 프로젝트 경로 끝의 구분자는 버린다.
        StringBuilder<256> slashed(allocator);
        slashed.AppendFormat("{}/", project.Root());
        REQUIRE(FindSparksPackageFolders(platform::PhysicalFileSystem(), slashed.View(), "",
                                         folders, problem));
        REQUIRE(folders.Size() == 5);
        CHECK(IsFolder(folders[4], project.Root(), "Sdk/Templates", allocator));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksPackageFolders_Refusals) {
    SparksScanProject project("refused");
    REQUIRE(project.made);
    SystemAllocator allocator;
    {
        Array<String> folders(allocator);
        String problem(allocator);
        platform::FileSystem& files = platform::PhysicalFileSystem();
        auto empty = FindSparksPackageFolders(files, project.Root(), "", folders, problem);
        REQUIRE(empty);
        CHECK(empty.Value());
        CHECK(folders.IsEmpty());

        // 프로젝트 폴더 자체가 패키지면 안의 패키지도 답하지 않는다.
        REQUIRE(project.Write("Scripts/SparksPackage.json5", PackageFileTicks));
        REQUIRE(FindSparksPackageFolders(files, project.Root(), "", folders, problem));
        CHECK(folders.Size() == 1);
        REQUIRE(project.Write("SparksPackage.json5", PackageFileTicks));
        StringBuilder<256> rootFile(allocator);
        rootFile.AppendFormat("{}/SparksPackage.json5", project.Root());
        auto rooted = FindSparksPackageFolders(files, project.Root(), "", folders, problem);
        REQUIRE(rooted);
        CHECK(!rooted.Value());
        CHECK(folders.IsEmpty());
        CHECK(problem.View().Contains("the project folder is a Sparks package",
                                      StringComparison::CaseSensitive));

        // 폴더 링크는 따라가지 않고 거부한다. 빼는 폴더 안의 링크는 보지 않는다.
        REQUIRE(files.Delete(rootFile.View().Data(), rootFile.View().ByteCount()));
        StringBuilder<256> link(allocator);
        link.AppendFormat("{}/Linked", project.Root());
        if (test::CreateDirectoryLink(link.CString(), "Scripts") == test::FileLinkResult::Created) {
            auto linked = FindSparksPackageFolders(files, project.Root(), "", folders, problem);
            REQUIRE(linked);
            CHECK(!linked.Value());
            CHECK(folders.IsEmpty());
            CHECK(problem.View().Contains("Linked", StringComparison::CaseSensitive));
            CHECK(platform::DeleteDirectoryTree(files, link.View().Data(), link.ByteCount()));
        }

        CHECK(FindSparksPackageFolders(files, "", "", folders, problem).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(FindSparksPackageFolders(files, "rocks-no-such-project", "", folders, problem)
                  .Error() == ErrorCode::NotFound);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksPackageFolders_AllocationFailure) {
    SparksScanProject project("folders-alloc");
    REQUIRE(project.made);
    REQUIRE(project.Write("Scripts/Ai/SparksPackage.json5", PackageFileTicks));
    REQUIRE(project.Write("Plugins/Weapons/Sparks/SparksPackage.json5", PackageFileTicks));
    SystemAllocator backing;
    uint64 attempts = 0;
    for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
        test::NFailAllocator allocator(backing);
        {
            Array<String> folders(allocator);
            String problem(allocator);
            allocator.FailOnAttempt(failAt); // 0이면 실패 없이 세기만 한다
            auto found = FindSparksPackageFolders(platform::PhysicalFileSystem(), project.Root(),
                                                  "", folders, problem);
            attempts = failAt == 0 ? allocator.Attempts() : attempts;
            allocator.DisableFailure();
            CHECK(found || found.Error() == ErrorCode::OutOfMemory);
            CHECK(folders.Size() == (found ? 2u : 0u));
        }

        CHECK(backing.Stats().liveAllocations == 0);
    }

    CHECK(attempts > 0);
}

} // namespace sparks_package_folders_tests_file
