#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <TestSupport/Test.h>

// Editor 타깃 Sparks 프로그램 목록 경로 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절
// f-D1): Rocks.Build GameProjectLayout.DefaultOutput과 같은 철자(호스트·이름·구성 소문자, Editor
// 접미사), 끝 구분자, 빈 인자·ASCII 밖 이름 거부를 본다.
namespace sparks_program_file_tests_file {

using namespace rocks;
using namespace rocks::editor;

TEST(SparksProgramFile_FollowsTheGameOutputLayout) {
    SystemAllocator allocator;
    StringBuilder<256> path(allocator);
    REQUIRE(SparksProgramFile("C:/Games/Cave", "CaveRun", "Development", path));
    StringBuilder<256> expected(allocator);
    expected.AppendFormat("C:/Games/Cave/out/{}-caveruneditor-development/Sparks/"
                          "Program.sparkprogram.json",
                          SparksHostPlatformName);
    CHECK(path.View() == expected.View());

    // 끝 구분자는 하나로 접는다.
    REQUIRE(SparksProgramFile("C:/Games/Cave\\/", "CaveRun", "Debug", path));
    expected.Clear();
    expected.AppendFormat("C:/Games/Cave/out/{}-caveruneditor-debug/Sparks/"
                          "Program.sparkprogram.json",
                          SparksHostPlatformName);
    CHECK(path.View() == expected.View());
}

TEST(SparksProgramFile_RejectsBadInput) {
    SystemAllocator allocator;
    StringBuilder<256> path(allocator);
    path.Append("stale");
    auto empty = SparksProgramFile("", "CaveRun", "Debug", path);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    CHECK(path.View().IsEmpty());
    auto noName = SparksProgramFile("C:/Games/Cave", "", "Debug", path);
    CHECK(!noName && noName.Error() == ErrorCode::InvalidArgument);
    auto noConfiguration = SparksProgramFile("C:/Games/Cave", "CaveRun", "", path);
    CHECK(!noConfiguration && noConfiguration.Error() == ErrorCode::InvalidArgument);
    // C#의 ToLowerInvariant와 어긋날 수 있는 ASCII 밖 이름은 받지 않는다.
    auto wide = SparksProgramFile("C:/Games/Cave", "\xC3\x84rger", "Debug", path);
    CHECK(!wide && wide.Error() == ErrorCode::InvalidArgument);
    CHECK(path.View().IsEmpty());
}

} // namespace sparks_program_file_tests_file
