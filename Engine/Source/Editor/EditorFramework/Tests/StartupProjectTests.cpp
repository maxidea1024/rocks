#include <EditorFramework/Shell/StartupProject.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <Projects/AutoLoadProject.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// "Load on Startup" 설정 시험이다(Docs/Design/RocksStrata 43장 STD262): 파일의 있고 없음이 값,
// 바꾸기가 파일을 쓰고 지움, 연 프로젝트로 고쳐 쓰기, 진행 표지, 틀린 파일, 읽지 못하는 파일,
// 파일에 붙지 않은 객체.
namespace startup_project_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr StringView ScenePath = "D:/Games/Scene/Scene.rocksproject";
constexpr StringView OtherPath = "D:/Games/Other/Other.rocksproject";

// 시험 폴더(현재 폴더 아래 — 끝나면 지운다)와 그 안 자동 로드 파일이다.
struct StartupFolder {
    explicit StartupFolder(const char* tag) noexcept : file(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-startup-project-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        REQUIRE(file.TryAppend(StringView(root, rootBytes)));
        REQUIRE(file.TryAppend("/AutoLoadProject.txt"));
    }

    ~StartupFolder() noexcept {
        CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
    }

    // 파일이 있으면 참이고 project에 내용을 둔다.
    bool Read(String& project) const noexcept {
        auto exists = ReadAutoLoadProject(file.View(), project);
        CHECK(exists);
        return exists && exists.Value();
    }

    SystemAllocator allocator;
    String file;
    char root[96] = {};
    usize rootBytes = 0;
};

} // namespace

TEST(StartupProject_FilePresenceIsTheValue) {
    StartupFolder folder("presence");
    StartupProject startup(folder.allocator);
    REQUIRE(startup.Open(folder.file.View()));
    CHECK(startup.Mode() == StartupProjectMode::HomePanel);
    CHECK(startup.CanChange());

    // 홈에서 고르면(아직 연 프로젝트 없음) 빈 파일이다.
    String project(folder.allocator);
    REQUIRE(startup.SetMode(StartupProjectMode::MostRecentProject));
    CHECK(folder.Read(project));
    CHECK(project.IsEmpty());

    StartupProject reopened(folder.allocator);
    REQUIRE(reopened.Open(folder.file.View()));
    CHECK(reopened.Mode() == StartupProjectMode::MostRecentProject);
    REQUIRE(reopened.SetMode(StartupProjectMode::HomePanel));
    CHECK(!folder.Read(project));
}

TEST(StartupProject_CurrentProjectIsKeptOnlyWhenChosen) {
    StartupFolder folder("current");
    String project(folder.allocator);
    StartupProject startup(folder.allocator);
    REQUIRE(startup.Open(folder.file.View()));
    // Home Panel이면 프로젝트를 열어도 파일을 만들지 않는다.
    startup.SetCurrentProject(ScenePath);
    startup.StoreCurrentProject();
    CHECK(!folder.Read(project));
    // 사람이 고르면 바로 지금 프로젝트를 쓴다.
    REQUIRE(startup.SetMode(StartupProjectMode::MostRecentProject));
    CHECK(folder.Read(project));
    CHECK(project.View() == ScenePath);
    // 알리기만 하면 파일은 그대로다(게임 모듈을 붙이지 못한 실행).
    startup.SetCurrentProject(OtherPath);
    CHECK(folder.Read(project));
    CHECK(project.View() == ScenePath);
    startup.StoreCurrentProject();
    CHECK(folder.Read(project));
    CHECK(project.View() == OtherPath);
}

TEST(StartupProject_FinishStartupClearsTheMarker) {
    StartupFolder folder("marker");
    REQUIRE(WriteAutoLoadInProgress(folder.file.View()));
    StartupProject startup(folder.allocator);
    // 파일에 붙기 전에는 아무것도 지우지 않는다.
    startup.FinishStartup();
    auto marked = HasAutoLoadInProgress(folder.file.View());
    REQUIRE(marked);
    CHECK(marked.Value());
    REQUIRE(startup.Open(folder.file.View()));
    startup.FinishStartup();
    marked = HasAutoLoadInProgress(folder.file.View());
    REQUIRE(marked);
    CHECK(!marked.Value());
}

TEST(StartupProject_BrokenFileIsReplacedByTheNextProject) {
    StartupFolder folder("broken");
    constexpr StringView Broken = "one\ntwo";
    platform::File file;
    REQUIRE(file.Open(platform::PhysicalFileSystem(), folder.file.View().Data(),
                      folder.file.View().ByteCount(), platform::FileOpenMode::CreateAlways));
    REQUIRE(file.WriteAll(Broken.Data(), Broken.ByteCount()).status);
    REQUIRE(file.Close());

    StartupProject startup(folder.allocator);
    REQUIRE(startup.Open(folder.file.View()));
    CHECK(startup.Mode() == StartupProjectMode::MostRecentProject);
    startup.SetCurrentProject(ScenePath);
    startup.StoreCurrentProject();
    String project(folder.allocator);
    CHECK(folder.Read(project));
    CHECK(project.View() == ScenePath);
}

// 프로젝트 없이 켠 실행은 남아 있는 다음 프로젝트를 지우지 않는다.
TEST(StartupProject_NoCurrentProjectKeepsTheFile) {
    StartupFolder folder("nocurrent");
    REQUIRE(WriteAutoLoadProject(folder.file.View(), ScenePath));
    StartupProject startup(folder.allocator);
    REQUIRE(startup.Open(folder.file.View()));
    startup.StoreCurrentProject();
    String project(folder.allocator);
    CHECK(folder.Read(project));
    CHECK(project.View() == ScenePath);
}

// 자동 로드 파일 자리에 폴더가 있으면 읽지 못한다: 값을 바꾸지 못하고 아무것도 덮어쓰지 않는다.
// 진행 표지는 그래도 지운다(첫 화면까지 왔다).
TEST(StartupProject_UnreadableFileCannotBeChanged) {
    StartupFolder folder("unreadable");
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), folder.file.View().Data(),
                                        folder.file.View().ByteCount()));
    REQUIRE(WriteAutoLoadInProgress(folder.file.View()));
    StartupProject startup(folder.allocator);
    REQUIRE(startup.Open(folder.file.View()));
    CHECK(!startup.CanChange());
    CHECK(startup.Mode() == StartupProjectMode::HomePanel);
    CHECK(startup.SetMode(StartupProjectMode::MostRecentProject).Error() == ErrorCode::Unsupported);
    CHECK(startup.Mode() == StartupProjectMode::HomePanel);
    startup.FinishStartup();
    auto marked = HasAutoLoadInProgress(folder.file.View());
    REQUIRE(marked);
    CHECK(!marked.Value());
}

TEST(StartupProject_WithoutFileKeepsTheValueInMemory) {
    SystemAllocator allocator;
    StartupProject startup(allocator);
    CHECK(startup.CanChange());
    REQUIRE(startup.SetMode(StartupProjectMode::MostRecentProject));
    CHECK(startup.Mode() == StartupProjectMode::MostRecentProject);
    CHECK(startup.Open(StringView()).Error() == ErrorCode::InvalidArgument);
}

} // namespace startup_project_tests_file
