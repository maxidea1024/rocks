#include "ProjectTestTree.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Projects/AutoLoadProject.h>
#include <TestSupport/Test.h>

// 자동 로드 프로젝트 파일 시험이다(Docs/Design/RocksStrata 43장 STD262): 없음·왕복·빈 파일, 끝
// 줄바꿈, 틀린 내용 거부, 진행 표지, 사용자 폴더 경로.
using namespace rocks;
using namespace rocks::projects_test;

namespace auto_load_project_tests_file {

namespace {

// 시험 폴더 아래 자동 로드 파일 경로다(폴더 `Editor`는 아직 없다 — 쓰기가 만든다).
struct AutoLoadPath {
    explicit AutoLoadPath(const ProjectTestTree& tree) noexcept {
        made = text.TryAppendFormat("{}/Editor/AutoLoadProject.txt", tree.Root()).IsOk();
    }

    StringView View() const noexcept {
        return text.View();
    }

    char storage[256] = {};
    FixedStringBuilder text{Span<char>(storage)};
    bool made = false;
};

} // namespace

TEST(AutoLoadProject_MissingFileMeansHomePanel) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    const AutoLoadPath file(tree);
    REQUIRE(file.made);
    SystemAllocator allocator;
    String project(allocator);
    REQUIRE(project.TryAssign("old"));

    auto exists = ReadAutoLoadProject(file.View(), project);
    REQUIRE(exists);
    CHECK(!exists.Value());
    CHECK(project.IsEmpty());
    // 없는 파일·표지 지우기는 성공이다.
    CHECK(RemoveAutoLoadProject(file.View()));
    CHECK(RemoveAutoLoadInProgress(file.View()));
}

TEST(AutoLoadProject_WriteReadRemoveRoundTrip) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    const AutoLoadPath file(tree);
    REQUIRE(file.made);
    SystemAllocator allocator;
    String project(allocator);

    REQUIRE(WriteAutoLoadProject(file.View(), "D:/게임/Scene/Scene.rocksproject"));
    auto exists = ReadAutoLoadProject(file.View(), project);
    REQUIRE(exists);
    CHECK(exists.Value());
    CHECK(project.View() == StringView("D:/게임/Scene/Scene.rocksproject"));

    // 빈 파일도 "Most Recent Project"다(홈에서 고른 경우).
    REQUIRE(WriteAutoLoadProject(file.View(), StringView()));
    exists = ReadAutoLoadProject(file.View(), project);
    REQUIRE(exists);
    CHECK(exists.Value());
    CHECK(project.IsEmpty());

    REQUIRE(RemoveAutoLoadProject(file.View()));
    exists = ReadAutoLoadProject(file.View(), project);
    REQUIRE(exists);
    CHECK(!exists.Value());
}

TEST(AutoLoadProject_ReadTrimsLineEndAndRejectsOtherText) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(tree.MakeDirectory("Editor"));
    const AutoLoadPath file(tree);
    REQUIRE(file.made);
    SystemAllocator allocator;
    String project(allocator);

    REQUIRE(tree.Write("Editor/AutoLoadProject.txt", "C:/A/A.rocksproject\r\n"));
    auto exists = ReadAutoLoadProject(file.View(), project);
    REQUIRE(exists);
    CHECK(exists.Value());
    CHECK(project.View() == StringView("C:/A/A.rocksproject"));

    // 여러 줄·UTF-8이 아닌 byte·NUL은 우리 파일이 아니다.
    const StringView broken[] = {"C:/A\nC:/B", StringView("\xC3\x28", 2), StringView("A\0B", 3)};
    for (const StringView text : broken) {
        REQUIRE(tree.Write("Editor/AutoLoadProject.txt", text));
        exists = ReadAutoLoadProject(file.View(), project);
        REQUIRE(!exists);
        CHECK(exists.Error() == ErrorCode::CorruptData);
        CHECK(project.IsEmpty());
    }
}

TEST(AutoLoadProject_InvalidArgumentsWriteNothing) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    const AutoLoadPath file(tree);
    REQUIRE(file.made);
    SystemAllocator allocator;
    String project(allocator);

    auto written = WriteAutoLoadProject(file.View(), "A\nB");
    REQUIRE(!written);
    CHECK(written.Error() == ErrorCode::InvalidArgument);
    auto exists = ReadAutoLoadProject(file.View(), project);
    REQUIRE(exists);
    CHECK(!exists.Value());

    CHECK(WriteAutoLoadProject(StringView(), "A").Error() == ErrorCode::InvalidArgument);
    CHECK(ReadAutoLoadProject(StringView(), project).Error() == ErrorCode::InvalidArgument);
    CHECK(RemoveAutoLoadProject(StringView()).Error() == ErrorCode::InvalidArgument);
    CHECK(HasAutoLoadInProgress(StringView()).Error() == ErrorCode::InvalidArgument);
    CHECK(WriteAutoLoadInProgress(StringView()).Error() == ErrorCode::InvalidArgument);
}

TEST(AutoLoadProject_InProgressMarkerIsSeparateFile) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    const AutoLoadPath file(tree);
    REQUIRE(file.made);
    SystemAllocator allocator;
    String project(allocator);

    auto marked = HasAutoLoadInProgress(file.View());
    REQUIRE(marked);
    CHECK(!marked.Value());

    REQUIRE(WriteAutoLoadProject(file.View(), "C:/A/A.rocksproject"));
    REQUIRE(WriteAutoLoadInProgress(file.View()));
    marked = HasAutoLoadInProgress(file.View());
    REQUIRE(marked);
    CHECK(marked.Value());

    // 표지를 지워도 자동 로드 파일은 그대로다.
    REQUIRE(RemoveAutoLoadInProgress(file.View()));
    marked = HasAutoLoadInProgress(file.View());
    REQUIRE(marked);
    CHECK(!marked.Value());
    auto exists = ReadAutoLoadProject(file.View(), project);
    REQUIRE(exists);
    CHECK(exists.Value());
}

TEST(AutoLoadProject_UserDataPathUsesForwardSlashes) {
    SystemAllocator allocator;
    String path(allocator);
    REQUIRE(MakeUserDataPath("Probe/File.txt", path));
    CHECK(path.View().EndsWith("/Probe/File.txt", StringComparison::CaseSensitive));
    CHECK(path.View().Find("\\", StringComparison::CaseSensitive) == StringView::NotFound);
    CHECK(MakeUserDataPath(StringView(), path).Error() == ErrorCode::InvalidArgument);
    CHECK(path.IsEmpty());
}

} // namespace auto_load_project_tests_file
