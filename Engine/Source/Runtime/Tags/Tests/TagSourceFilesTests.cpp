#include "TagsTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>

using namespace rocks;
namespace tag_source_files_tests_file {

using namespace rocks::tags;
using namespace rocks::tags::tagstest;

// 원천 폴더 읽기 시험이다(Docs/Design/TagDictionary.ko.md 4절 — `*.json5`만 이름 순, 하위 폴더
// 제외, 없는 폴더는 빈 원천, 파일 경로가 오류 위치).

TEST(Tags_DirectorySourcesInNameOrder) {
    SystemAllocator allocator;
    TagScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(folder.Write("B.json5", R"({ tags: [ { name: "Game.B", comment: "from B" } ] })"));
    REQUIRE(folder.Write(
        "A.json5", R"({ tags: [ { name: "Game.A" }, { name: "Game.B", comment: "from A" } ] })"));
    REQUIRE(folder.Write("Notes.txt", "not a tag source"));
    REQUIRE(folder.Write("Upper.JSON5", "{ broken"));
    REQUIRE(folder.MakeFolder("Nested.json5"));
    REQUIRE(folder.MakeFolder("Sub"));
    REQUIRE(folder.Write("Sub/C.json5", R"({ tags: [ { name: "Game.C" } ] })"));

    TagDictionaryBuilder builder(allocator);
    uint32 files = 99;
    REQUIRE(builder.TryAddDirectory(platform::PhysicalFileSystem(), folder.View(), &files));
    CHECK(files == 2);
    CHECK(builder.ErrorCount() == 0);

    // 끝에 '/'가 붙은 경로도 같은 파일을 읽는다(합치면 같은 태그).
    StringBuilder<192> slashed(allocator);
    REQUIRE(slashed.TryAppendFormat("{}/", folder.View()));
    REQUIRE(builder.TryAddDirectory(platform::PhysicalFileSystem(), slashed.View(), &files));
    CHECK(files == 2);

    TagDictionary dictionary(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(builder.TryBuild(dictionary, report));
    CHECK(dictionary.Count() == 3);
    CHECK(dictionary.Find("Game.A").IsValid());
    CHECK(dictionary.Find("Game.B").IsValid());
    CHECK(!dictionary.Find("Game.C").IsValid());
#if ROCKS_WITH_EDITOR_DATA
    // 이름 순으로 읽으므로 A.json5의 comment가 먼저다.
    CHECK(dictionary.Comment(dictionary.Find("Game.B")) == "from A");
#endif
}

TEST(Tags_DirectoryMissingAndBrokenSources) {
    SystemAllocator allocator;
    TagScratchDirectory folder;
    REQUIRE(folder.created);

    TagDictionaryBuilder builder(allocator);
    StringBuilder<192> missing(allocator);
    REQUIRE(missing.TryAppendFormat("{}/NoSuchFolder", folder.View()));
    uint32 files = 99;
    REQUIRE(builder.TryAddDirectory(platform::PhysicalFileSystem(), missing.View(), &files));
    CHECK(files == 0);
    CHECK(builder.ErrorCount() == 0);

    REQUIRE(folder.Write("Bad.json5", "{ tags: [ { name: \"A..B\" } ] }"));
    REQUIRE(builder.TryAddDirectory(platform::PhysicalFileSystem(), folder.View(), &files));
    CHECK(files == 1);
    CHECK(builder.ErrorCount() == 1);
    TagDictionary dictionary(allocator);
    StringBuilder<512> report(allocator);
    CHECK(!builder.TryBuild(dictionary, report));
    StringBuilder<192> origin(allocator);
    REQUIRE(origin.TryAppendFormat("{}/Bad.json5:1:19: tag name 'A..B' is invalid", folder.View()));
    CHECK(ReportContains(report.View(), origin.View()));
}

} // namespace tag_source_files_tests_file
