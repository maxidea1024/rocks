#include "SparksScanTestProject.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <EditorBackend/ProjectBuild/SparksSchemaFolders.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Sparks schema 폴더 찾기 시험이다(Docs/Design/LevelScript 11.10절 LS4c5): 저장 컴파일과 같은
// 폴더와 차례, 없는 폴더의 까닭, 잘못된 인자, 할당 실패.
namespace sparks_schema_folders_tests_file {

using namespace rocks;
using namespace rocks::editor;
using sparks_scan_test::SparksScanProject;

namespace {

constexpr int64 SchemaFileTicks = 638000000000000000;
constexpr const char* EngineSchemaFile =
    "Sdk/Configurations/Debug/Editor/Sparks/Schema/World.sparkbind.json";
constexpr const char* DictionaryFile = "Intermediate/Sparks/Project.sparkdict.json";

// 시험 프로젝트 안에 SDK를 함께 둔다.
struct SchemaBench {
    SchemaBench(const char* tag, Allocator& allocator) noexcept
        : project(tag), sdk(allocator), gameFile(allocator) {
        REQUIRE(project.made);
        sdk.AppendFormat("{}/Sdk", project.Root());
        gameFile.AppendFormat("out/{}-caveeditor-debug/Metadata/Cave.sparkbind.json",
                              SparksHostPlatformName);
        REQUIRE(sdk.Status());
        REQUIRE(gameFile.Status());
    }

    bool Write(const char* file) const noexcept {
        return project.Write(file, SchemaFileTicks);
    }

    SparksSchemaLocation Location() const noexcept {
        return {.projectDirectory = project.Root(),
                .projectName = "Cave",
                .configuration = "Debug",
                .sdkRoot = sdk.View()};
    }

    SparksScanProject project;
    StringBuilder<256> sdk;
    StringBuilder<256> gameFile;
};

bool EndsWith(StringView text, StringView end) noexcept {
    return text.ByteCount() >= end.ByteCount() &&
           StringView(text.Data() + (text.ByteCount() - end.ByteCount()), end.ByteCount()) == end;
}

} // namespace

TEST(SparksSchemaFolders_FollowTheSaveCompile) {
    SystemAllocator allocator;
    {
        SchemaBench bench("schemas", allocator);
        platform::FileSystem& files = platform::PhysicalFileSystem();
        Array<String> folders(allocator);
        String problem(allocator);

        auto noEngine = FindSparksSchemaFolders(files, bench.Location(), folders, problem);
        REQUIRE(noEngine);
        CHECK(!noEngine.Value());
        CHECK(problem.View().Contains("export the SDK again", StringComparison::CaseSensitive));

        REQUIRE(bench.Write(EngineSchemaFile));
        auto noGame = FindSparksSchemaFolders(files, bench.Location(), folders, problem);
        REQUIRE(noGame);
        CHECK(!noGame.Value());
        CHECK(folders.IsEmpty());
        CHECK(problem.View().Contains("build the project first", StringComparison::CaseSensitive));

        // 사전은 없어도 된다.
        REQUIRE(bench.Write(bench.gameFile.CString()));
        auto noDictionary = FindSparksSchemaFolders(files, bench.Location(), folders, problem);
        REQUIRE(noDictionary);
        CHECK(noDictionary.Value());
        CHECK(problem.IsEmpty());
        CHECK(folders.Size() == 2);

        REQUIRE(bench.Write(DictionaryFile));
        REQUIRE(FindSparksSchemaFolders(files, bench.Location(), folders, problem));
        REQUIRE(folders.Size() == 3);
        CHECK(EndsWith(folders[0].View(), "/Sdk/Configurations/Debug/Editor/Sparks/Schema"));
        CHECK(EndsWith(folders[1].View(), "-caveeditor-debug/Metadata"));
        CHECK(EndsWith(folders[2].View(), "/Intermediate/Sparks"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksSchemaFolders_RejectsBadInput) {
    SystemAllocator allocator;
    SchemaBench bench("schemas-bad", allocator);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    Array<String> folders(allocator);
    String problem(allocator);
    SparksSchemaLocation location = bench.Location();
    location.sdkRoot = {};
    CHECK(FindSparksSchemaFolders(files, location, folders, problem).Error() ==
          ErrorCode::InvalidArgument);
    location = bench.Location();
    location.configuration = {};
    CHECK(FindSparksSchemaFolders(files, location, folders, problem).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(SparksSchemaFolders_AllocationFailure) {
    SystemAllocator backing;
    {
        SchemaBench bench("schemas-alloc", backing);
        REQUIRE(bench.Write(EngineSchemaFile));
        REQUIRE(bench.Write(bench.gameFile.CString()));
        const usize before = backing.Stats().liveAllocations;
        uint64 attempts = 0;
        for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
            test::NFailAllocator allocator(backing);
            {
                Array<String> folders(allocator);
                String problem(allocator);
                allocator.FailOnAttempt(failAt); // 0이면 실패 없이 세기만 한다
                auto found = FindSparksSchemaFolders(platform::PhysicalFileSystem(),
                                                     bench.Location(), folders, problem);
                attempts = failAt == 0 ? allocator.Attempts() : attempts;
                allocator.DisableFailure();
                CHECK(found || found.Error() == ErrorCode::OutOfMemory);
                CHECK(folders.Size() == (found ? 2u : 0u));
            }

            CHECK(backing.Stats().liveAllocations == before);
        }

        CHECK(attempts > 0);
    }
}

} // namespace sparks_schema_folders_tests_file
