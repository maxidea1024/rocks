#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/Shell/ShellSparksDictionary.h"

#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ToolPlugins.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Projects/ProjectPluginSet.h>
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

constexpr StringView EngineTags = R"json5({
  tags: [
    { name: "Engine.Base" },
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

// 켜진 플러그인이 없는 목록이다(읽지 않은 목록은 비어 있다).
const ProjectPluginSet ShellSparksNoPlugins;

// 사전 파일 읽기 상한이다.
constexpr uint64 MaxDictionaryBytes = 1024 * 1024;
// 시험 시각이다(지연 전·뒤).
constexpr double StartSeconds = 100.0;
constexpr double BeforeDelaySeconds = StartSeconds + SparksDictionaryRefreshDelaySeconds * 0.5;
constexpr double AfterDelaySeconds = StartSeconds + SparksDictionaryRefreshDelaySeconds * 2.0;

// project/<folder>/<name>에 text를 쓴다(폴더를 만든다).
bool WriteProjectFile(Allocator& allocator, const asset_database_test::TempProject& project,
                      StringView folder, StringView name, StringView text) noexcept {
    auto directory = Path::Combine(allocator, project.Root(), folder);
    if (!directory || !platform::MakeDirectoryTree(platform::PhysicalFileSystem(),
                                                   directory.Value().View().Data(),
                                                   directory.Value().View().ByteCount())) {
        return false;
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory.Value().View(),
                               name, bytes)
        .IsOk();
}

// project/Config/<folder>/Game.json5에 text를 쓴다.
bool WriteSource(Allocator& allocator, const asset_database_test::TempProject& project,
                 StringView folder, StringView text) noexcept {
    auto config = Path::Combine(allocator, "Config", folder);
    return config &&
           WriteProjectFile(allocator, project, config.Value().View(), "Game.json5", text);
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

    ShellSparksDictionary dictionary(allocator, layout, ShellSparksNoPlugins, nullptr);
    StringBuilder<256> early(allocator);
    CHECK(!dictionary.WriteText(early) && dictionary.FilePath().IsEmpty());

    // 시작이 처음 쓴다(자리는 Intermediate/Sparks).
    REQUIRE(dictionary.Start(SparksDictionaryOutput::File));
    CHECK(dictionary.Start(SparksDictionaryOutput::File).Error() == ErrorCode::AlreadyExists);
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

    ShellSparksDictionary dictionary(allocator, layout, ShellSparksNoPlugins, nullptr);
    REQUIRE(dictionary.Start(SparksDictionaryOutput::Text));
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

TEST(ShellSparksDictionary_EngineAndProjectSourcesMerge) {
    SystemAllocator allocator;
    asset_database_test::TempProject engine("sparks-dictionary-engine");
    asset_database_test::TempProject project("sparks-dictionary-project");
    REQUIRE(engine.made && project.made);
    REQUIRE(WriteSource(allocator, engine, SparksTagSourceDirectoryName, EngineTags));
    REQUIRE(WriteSource(allocator, project, SparksTagSourceDirectoryName, FirstTags));

    // 엔진·프로젝트 Config 둘 다 읽는다(STD170).
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), engine.Root()));
    ShellSparksDictionary dictionary(allocator, layout, ShellSparksNoPlugins, nullptr);
    REQUIRE(dictionary.Start(SparksDictionaryOutput::Text));
    CHECK(dictionary.SourceCount() == 2);
    StringBuilder<1024> text(allocator);
    REQUIRE(dictionary.WriteText(text));
    CHECK(text.View().Contains("\"Engine.Base\"", StringComparison::CaseSensitive));
    CHECK(text.View().Contains("\"Damage.Fire\"", StringComparison::CaseSensitive));

    // 엔진 전용 실행은 같은 Config 폴더를 한 번만 읽는다(두 번이면 같은 태그가 겹친다).
    ProjectLayout engineOnly(allocator);
    REQUIRE(engineOnly.Initialize(engine.Root(), engine.Root()));
    ShellSparksDictionary single(allocator, engineOnly, ShellSparksNoPlugins, nullptr);
    REQUIRE(single.Start(SparksDictionaryOutput::Text));
    CHECK(single.SourceCount() == 1);
    StringBuilder<1024> engineText(allocator);
    REQUIRE(single.WriteText(engineText));
    CHECK(engineText.View().Contains("\"Engine.Base\"", StringComparison::CaseSensitive));
}

TEST(ShellSparksDictionary_WatchChangesMarkOnlySources) {
    SystemAllocator allocator;
    asset_database_test::TempProject project("sparks-dictionary-changes");
    REQUIRE(project.made);
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));
    ShellSparksDictionary dictionary(allocator, layout, ShellSparksNoPlugins, nullptr);
    REQUIRE(dictionary.Start(SparksDictionaryOutput::File));

    const auto note = [&dictionary](platform::DirectoryChangeKind kind, StringView path,
                                    StringView oldPath) noexcept {
        platform::DirectoryChange change;
        change.kind = kind;
        change.path = path.Data();
        change.pathBytes = path.ByteCount();
        change.oldPath = oldPath.Data();
        change.oldPathBytes = oldPath.ByteCount();
        return dictionary.NoteChange(change, StartSeconds);
    };
    using Kind = platform::DirectoryChangeKind;
    CHECK(note(Kind::Modified, "Tags/Game.json5", ""));
    CHECK(note(Kind::Added, "InputActions/New.json5", ""));
    CHECK(!note(Kind::Modified, "Engine.json5", ""));
    CHECK(!note(Kind::Added, "Other/Tags/Game.json5", ""));
    CHECK(note(Kind::Renamed, "Old/Game.json5", "Tags/Game.json5"));
    // Overflow는 원천을 덮을 때만이다(빈 경로는 루트 전체).
    CHECK(note(Kind::Overflow, "", ""));
    CHECK(note(Kind::Overflow, "Tags", ""));
    CHECK(note(Kind::Overflow, "InputActions/Sub", ""));
    CHECK(!note(Kind::Overflow, "Other", ""));
    CHECK(note(Kind::RootRemoved, "", ""));
    CHECK(dictionary.IsStale());
}

TEST(ShellSparksDictionary_ContinuousChangesWaitAtMostTheMaximum) {
    SystemAllocator allocator;
    asset_database_test::TempProject project("sparks-dictionary-max-wait");
    REQUIRE(project.made);
    REQUIRE(WriteSource(allocator, project, SparksTagSourceDirectoryName, FirstTags));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));
    ShellSparksDictionary dictionary(allocator, layout, ShellSparksNoPlugins, nullptr);
    REQUIRE(dictionary.Start(SparksDictionaryOutput::File));
    REQUIRE(dictionary.WriteCount() == 1);
    REQUIRE(WriteSource(allocator, project, SparksTagSourceDirectoryName, SecondTags));

    // 지연보다 짧은 간격으로 표시가 이어져도 첫 표시 뒤 최대 대기에 쓴다(STD173).
    double now = StartSeconds;
    dictionary.MarkStale(now);
    while (now - StartSeconds < SparksDictionaryRefreshMaxWaitSeconds) {
        dictionary.Tick(now);
        CHECK(dictionary.WriteCount() == 1);
        now += SparksDictionaryRefreshDelaySeconds * 0.5;
        dictionary.MarkStale(now);
    }

    dictionary.Tick(now);
    CHECK(dictionary.WriteCount() == 2);
}

TEST(ShellSparksDictionary_FailedWriteRetriesThenWaitsForSources) {
    SystemAllocator allocator;
    asset_database_test::TempProject project("sparks-dictionary-retry");
    REQUIRE(project.made);
    REQUIRE(WriteSource(allocator, project, SparksTagSourceDirectoryName, FirstTags));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));

    // 사전 파일 자리에 폴더를 두어 쓰기를 막는다(원천 오류가 아닌 실패).
    auto blocker = Path::Combine(allocator, layout.IntermediateDirectory(), "Sparks");
    REQUIRE(blocker);
    auto blockerFile = Path::Combine(allocator, blocker.Value().View(), SparksDictionaryFileName);
    REQUIRE(blockerFile);
    const StringView blocked = blockerFile.Value().View();
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), blocked.Data(),
                                        blocked.ByteCount()));

    ShellSparksDictionary dictionary(allocator, layout, ShellSparksNoPlugins, nullptr);
    REQUIRE(dictionary.Start(SparksDictionaryOutput::File));
    CHECK(dictionary.WriteCount() == 0 && !dictionary.IsStale());

    // 다음 Tick이 다시 해 보기를 표시하고 지연 뒤 쓴다 — 한도만큼 다시 해 본 뒤 멈춘다.
    double now = StartSeconds;
    for (uint32 attempt = 0; attempt < SparksDictionaryRetryLimit; ++attempt) {
        dictionary.Tick(now);
        CHECK(dictionary.IsStale());
        now += SparksDictionaryRefreshDelaySeconds;
        dictionary.Tick(now);
    }

    dictionary.Tick(now);
    CHECK(!dictionary.IsStale() && dictionary.WriteCount() == 0);

    // 막힘이 풀리고 원천이 바뀌면 다시 쓴다.
    REQUIRE(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), blocked.Data(),
                                          blocked.ByteCount()));
    dictionary.MarkStale(now);
    dictionary.Tick(now + SparksDictionaryRefreshDelaySeconds);
    CHECK(dictionary.WriteCount() == 1);
    Array<uint8> text(allocator);
    REQUIRE(ReadDictionary(dictionary, text));
    CHECK(TextOf(text).Contains("\"Damage.Fire\"", StringComparison::CaseSensitive));
}

// 켜진 플러그인의 `Config`도 원천이다(Docs/Design/ModularGameplay 6.1절): 꺼진 플러그인은 보지
// 않고, `Config`가 없는 플러그인이 있어도 감시가 열리며, 플러그인 원천을 고치면 다시 쓴다.
TEST(ShellSparksDictionary_ReadsEnabledPlugins) {
    SystemAllocator allocator;
    asset_database_test::TempProject project("sparks-dictionary-plugins");
    REQUIRE(project.made);
    REQUIRE(WriteProjectFile(allocator, project, "", "Shop.rocksproject",
                             R"({ "fileVersion": 1, "engineVersion": "0.1",
                                  "targetPlatforms": ["Windows"],
                                  "plugins": [ { "name": "Bare", "enabled": true },
                                               { "name": "Fishing", "enabled": true } ] })"));
    constexpr StringView PluginText =
        R"({ "fileVersion": 1, "version": 1, "versionName": "1", "friendlyName": "Test" })";
    REQUIRE(WriteProjectFile(allocator, project, "Plugins/Bare", "Bare.rocksplugin", PluginText));
    REQUIRE(
        WriteProjectFile(allocator, project, "Plugins/Fishing", "Fishing.rocksplugin", PluginText));
    REQUIRE(
        WriteProjectFile(allocator, project, "Plugins/Unused", "Unused.rocksplugin", PluginText));
    REQUIRE(WriteProjectFile(allocator, project, "Plugins/Fishing/Config/Tags", "Fishing.json5",
                             R"json5({ tags: [ { name: "Fishing.Cast" } ] })json5"));
    REQUIRE(WriteProjectFile(allocator, project, "Plugins/Unused/Config/Tags", "Unused.json5",
                             R"json5({ tags: [ { name: "Unused.Tag" } ] })json5"));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));
    ProjectPluginSet plugins;
    REQUIRE(ResolveToolPlugins(layout, plugins));

    ShellSparksDictionary dictionary(allocator, layout, plugins, nullptr);
    REQUIRE(dictionary.Start(SparksDictionaryOutput::WatchedFile));
    // 프로젝트, Bare, Fishing이다.
    CHECK(dictionary.SourceCount() == 3);
    CHECK(dictionary.WriteCount() == 1);
    Array<uint8> text(allocator);
    REQUIRE(ReadDictionary(dictionary, text));
    CHECK(TextOf(text).Contains("\"Fishing.Cast\"", StringComparison::CaseSensitive));
    CHECK(!TextOf(text).Contains("Unused.Tag", StringComparison::CaseSensitive));

    REQUIRE(WriteProjectFile(allocator, project, "Plugins/Fishing/Config/Tags", "Fishing.json5",
                             R"json5({ tags: [ { name: "Fishing.Reel" } ] })json5"));
    // 감시 이벤트가 언제 오는지에 기대지 않도록 표시는 직접 넣는다.
    dictionary.MarkStale(StartSeconds);
    dictionary.Tick(StartSeconds + SparksDictionaryRefreshMaxWaitSeconds);
    CHECK(dictionary.WriteCount() == 2);
    REQUIRE(ReadDictionary(dictionary, text));
    CHECK(TextOf(text).Contains("\"Fishing.Reel\"", StringComparison::CaseSensitive));
}

} // namespace rocks::editor
