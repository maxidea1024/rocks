#include "ProjectTestTree.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Projects/ProjectLocation.h>
#include <TestSupport/Test.h>

// 프로젝트 폴더 찾기 시험이다(Docs/Design/RocksStrata 30장): 위로 올라가는 FindProjectFrom과, 사람이
// 준 경로 그대로 푸는 ResolveProjectArgument(기술자 파일·폴더·끝 '/'·없는 파일·기술자 아닌 파일·
// 빈 인자·구분자 없는 상대 기술자).
using namespace rocks;
using namespace rocks::projects_test;

namespace project_location_tests_file {

TEST(ProjectLocation_FindFromWalksUpToFirstDescriptor) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(tree.MakeDirectory("Game/out/Debug/bin"));
    REQUIRE(tree.Write("Game/Zeta.rocksproject", "{}"));
    REQUIRE(tree.Write("Game/Alpha.rocksproject", "{}"));
    char nested[256];
    FixedStringBuilder nestedText{Span<char>(nested)};
    REQUIRE(nestedText.TryAppendFormat("{}/Game/out/Debug/bin", tree.Root()));
    SystemAllocator allocator;
    String directory(allocator);
    String name(allocator);
    REQUIRE(FindProjectFrom(nestedText.View(), directory, name));
    CHECK(directory.View().EndsWith("/Game", StringComparison::CaseSensitive));
    CHECK(name.View() == StringView("Alpha"));
}

TEST(ProjectLocation_ResolveArgumentDoesNotWalkUp) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(tree.MakeDirectory("Game/out/Debug/bin"));
    REQUIRE(tree.Write("Game/Zeta.rocksproject", "{}"));
    REQUIRE(tree.Write("Game/Alpha.rocksproject", "{}"));
    REQUIRE(tree.Write("Game/Notes.txt", "{}"));
    SystemAllocator allocator;
    String resolved(allocator);
    String resolvedName(allocator);

    // 기술자 파일이면 그 폴더와 이름이다.
    char gameText[256];
    FixedStringBuilder game{Span<char>(gameText)};
    REQUIRE(game.TryAppendFormat("{}/Game", tree.Root()));
    char alphaText[256];
    FixedStringBuilder alpha{Span<char>(alphaText)};
    REQUIRE(alpha.TryAppendFormat("{}/Alpha.rocksproject", game.View()));
    REQUIRE(ResolveProjectArgument(alpha.View(), resolved, resolvedName));
    CHECK(resolved.View().EndsWith("/Game", StringComparison::CaseSensitive));
    CHECK(resolvedName.View() == StringView("Alpha"));

    // 폴더면 그 안 첫 기술자이고 끝 '/'는 뺀다.
    char slashText[256];
    FixedStringBuilder slash{Span<char>(slashText)};
    REQUIRE(slash.TryAppendFormat("{}/", game.View()));
    REQUIRE(ResolveProjectArgument(slash.View(), resolved, resolvedName));
    CHECK(resolved.View() == game.View());
    CHECK(resolvedName.View() == StringView("Alpha"));

    // 기술자 없는 하위 폴더는 위로 올라가지 않고 NotFound다.
    char nestedText[256];
    FixedStringBuilder nested{Span<char>(nestedText)};
    REQUIRE(nested.TryAppendFormat("{}/out/Debug/bin", game.View()));
    CHECK(ResolveProjectArgument(nested.View(), resolved, resolvedName).Error() ==
          ErrorCode::NotFound);

    char missingText[256];
    FixedStringBuilder missing{Span<char>(missingText)};
    REQUIRE(missing.TryAppendFormat("{}/Beta.rocksproject", game.View()));
    CHECK(ResolveProjectArgument(missing.View(), resolved, resolvedName).Error() ==
          ErrorCode::NotFound);
    char notesText[256];
    FixedStringBuilder notes{Span<char>(notesText)};
    REQUIRE(notes.TryAppendFormat("{}/Notes.txt", game.View()));
    CHECK(ResolveProjectArgument(notes.View(), resolved, resolvedName).Error() ==
          ErrorCode::NotFound);
    CHECK(ResolveProjectArgument(StringView(), resolved, resolvedName).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(ProjectLocation_ResolveRelativeDescriptorIsCurrentDirectory) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);

    // 구분자 없는 상대 기술자 파일은 지금 폴더(".")다. 이름은 임시 폴더 이름을 빌린다.
    char relativeText[256];
    FixedStringBuilder relative{Span<char>(relativeText)};
    REQUIRE(relative.TryAppendFormat("{}.rocksproject", tree.Root()));
    REQUIRE(relative.TryAppend(StringView("\0", 1)));
    {
        platform::File file;
        REQUIRE(file.Open(relative.View().Data(), platform::FileOpenMode::CreateAlways) &&
                file.Close());
    }

    SystemAllocator allocator;
    String resolved(allocator);
    String resolvedName(allocator);
    const StringView relativeFile =
        relative.View().TryLeftBytes(relative.View().ByteCount() - 1).Value();
    const bool resolvedRelative =
        ResolveProjectArgument(relativeFile, resolved, resolvedName).IsOk();
    (void)platform::PhysicalFileSystem().Delete(relativeFile.Data(), relativeFile.ByteCount());
    CHECK(resolvedRelative);
    CHECK(resolved.View() == StringView("."));
    CHECK(resolvedName.View() == tree.Root());
}

} // namespace project_location_tests_file
