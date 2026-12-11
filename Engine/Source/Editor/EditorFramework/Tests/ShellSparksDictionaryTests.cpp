#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/Shell/ShellSparksDictionary.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>

// ShellSparksDictionary 시험이다(Docs/Design/RocksStrata 34장 34.4절): 임시 프로젝트의 Config
// 원천으로 사전 파일을 쓰고, 원천을 고치면 지연 뒤 다시 쓰며, 원천 오류·같은 내용이면 파일을 그대로
// 둔다.
namespace rocks::editor {

namespace {

constexpr StringView FirstTags = R"json5({
  tags: [
    { name: "Damage.Fire" },
  ],
})json5";

constexpr StringView SecondTags = R"json5({
  tags: [
    { name: "Damage.Fire" },
    { name: "Status.Frozen" },
  ],
})json5";

// 닫히지 않은 배열 — 원천 오류다.
constexpr StringView BrokenTags = R"json5({
  tags: [
    { name: "Damage.Fire" },
})json5";

constexpr StringView Actions = R"json5({
  actions: [
    { name: "Gameplay.Jump", id: "0b8f2c1d-3e4a-4b5c-8d6e-7f8091a2b3c4" },
  ],
})json5";

// 사전 파일 읽기 상한이다.
constexpr uint64 MaxDictionaryBytes = 1024 * 1024;
// 시험 시각이다(지연 전·뒤).
constexpr double StartSeconds = 100.0;
constexpr double BeforeDelaySeconds = StartSeconds + SparksDictionaryRefreshDelaySeconds * 0.5;
constexpr double AfterDelaySeconds = StartSeconds + SparksDictionaryRefreshDelaySeconds * 2.0;

// project/Config/<folder>/Game.json5에 text를 쓴다.
bool WriteSource(Allocator& allocator, const asset_database_test::TempProject& project,
                 StringView folder, StringView text) noexcept {
    auto config = Path::Combine(allocator, project.Root(), "Config");
    if (!config) {
        return false;
    }

    auto directory = Path::Combine(allocator, config.Value().View(), folder);
    if (!directory || !platform::MakeDirectoryTree(platform::PhysicalFileSystem(),
                                                   directory.Value().View().Data(),
                                                   directory.Value().View().ByteCount())) {
        return false;
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory.Value().View(),
                               "Game.json5", bytes)
        .IsOk();
}

// 사전 파일 글자를 out에 읽는다(없으면 거짓).
bool ReadDictionary(const ShellSparksDictionary& dictionary, Array<uint8>& out) noexcept {
    bool existed = false;
    return ReadWholeFile(platform::PhysicalFileSystem(), dictionary.FilePath(), MaxDictionaryBytes,
                         out, existed)
               .IsOk() &&
           existed;
}

StringView TextOf(const Array<uint8>& bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

} // namespace

TEST(ShellSparksDictionary_SourcePathsAreTagsAndInputActions) {
    CHECK(IsSparksDictionarySourcePath("Tags"));
    CHECK(IsSparksDictionarySourcePath("Tags/Game.json5"));
    CHECK(IsSparksDictionarySourcePath("InputActions"));
    CHECK(IsSparksDictionarySourcePath("InputActions/Sub/Game.json5"));
    CHECK(!IsSparksDictionarySourcePath(""));
    CHECK(!IsSparksDictionarySourcePath("Engine.json5"));
    CHECK(!IsSparksDictionarySourcePath("TagsOld/Game.json5"));
    CHECK(!IsSparksDictionarySourcePath("InputActionsBackup"));
    CHECK(!IsSparksDictionarySourcePath("Other/Tags/Game.json5"));
}

TEST(ShellSparksDictionary_WritesAndRefreshesAfterTheDelay) {
    SystemAllocator allocator;
    asset_database_test::TempProject project("sparks-dictionary");
    REQUIRE(project.made);
    REQUIRE(WriteSource(allocator, project, SparksTagSourceDirectoryName, FirstTags));
    REQUIRE(WriteSource(allocator, project, SparksActionSourceDirectoryName, Actions));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));

    ShellSparksDictionary dictionary(allocator, layout, nullptr);
    StringBuilder<256> early(allocator);
    CHECK(!dictionary.WriteText(early) && dictionary.FilePath().IsEmpty());

    // 시작이 처음 쓴다(자리는 Intermediate/Sparks).
    REQUIRE(dictionary.Start(true));
    CHECK(!dictionary.Start(true));
    CHECK(dictionary.WriteCount() == 1);
    CHECK(dictionary.FilePath().EndsWith("Intermediate/Sparks/Project.sparkdict.json"));
    Array<uint8> text(allocator);
    REQUIRE(ReadDictionary(dictionary, text));
    CHECK(TextOf(text).Contains("\"Damage.Fire\"", StringComparison::CaseSensitive));
    CHECK(TextOf(text).Contains("\"Gameplay.Jump\"", StringComparison::CaseSensitive));
    CHECK(!TextOf(text).Contains("\"cvars\"", StringComparison::CaseSensitive));

    // 원천을 고치면 지연 뒤에만 다시 쓴다.
    REQUIRE(WriteSource(allocator, project, SparksTagSourceDirectoryName, SecondTags));
    dictionary.MarkStale(StartSeconds);
    dictionary.Tick(BeforeDelaySeconds);
    CHECK(dictionary.IsStale() && dictionary.WriteCount() == 1);
    dictionary.Tick(AfterDelaySeconds);
    CHECK(dictionary.WriteCount() == 2);
    REQUIRE(ReadDictionary(dictionary, text));
    CHECK(TextOf(text).Contains("\"Status.Frozen\"", StringComparison::CaseSensitive));

    // 내용이 같으면 다시 쓰지 않는다.
    dictionary.MarkStale(AfterDelaySeconds);
    dictionary.Tick(AfterDelaySeconds + SparksDictionaryRefreshDelaySeconds * 2.0);
    CHECK(!dictionary.IsStale() && dictionary.WriteCount() == 2);

    // 원천 오류는 파일을 그대로 둔다(STD174).
    REQUIRE(WriteSource(allocator, project, SparksTagSourceDirectoryName, BrokenTags));
    dictionary.MarkStale(AfterDelaySeconds * 2.0);
    dictionary.Tick(AfterDelaySeconds * 3.0);
    CHECK(dictionary.WriteCount() == 2);
    StringBuilder<256> broken(allocator);
    CHECK(dictionary.WriteText(broken).Error() == ErrorCode::InvalidArgument);
    REQUIRE(ReadDictionary(dictionary, text));
    CHECK(TextOf(text).Contains("\"Status.Frozen\"", StringComparison::CaseSensitive));
}

TEST(ShellSparksDictionary_HeadlessStartWritesNothing) {
    SystemAllocator allocator;
    asset_database_test::TempProject project("sparks-dictionary-headless");
    REQUIRE(project.made);
    REQUIRE(WriteSource(allocator, project, SparksTagSourceDirectoryName, FirstTags));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));

    ShellSparksDictionary dictionary(allocator, layout, nullptr);
    REQUIRE(dictionary.Start(false));
    dictionary.MarkStale(StartSeconds);
    dictionary.Tick(AfterDelaySeconds);
    CHECK(dictionary.WriteCount() == 0);
    Array<uint8> text(allocator);
    CHECK(!ReadDictionary(dictionary, text));

    // 메모리 글자는 짓는다(self-test).
    StringBuilder<1024> written(allocator);
    REQUIRE(dictionary.WriteText(written));
    CHECK(written.View().Contains("\"Damage.Fire\"", StringComparison::CaseSensitive));
}

} // namespace rocks::editor
