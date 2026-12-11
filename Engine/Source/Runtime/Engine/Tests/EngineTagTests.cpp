#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>

// 엔진 계층 태그 사전 시험이다(Docs/Design/TagDictionary.ko.md 7절·11.3절 TD2b): Initialize가 원천
// 폴더와 C++ 선언으로 사전을 빌드하고 CreateWorld가 만든 World가 빌린다(WorldCreateDesc::tags가
// 있으면 그것), 원천 오류는 초기화 실패다.
using namespace rocks;
namespace engine_tag_tests_file {

namespace {

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다).
struct EngineTagFolder {
    EngineTagFolder() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-engine-tags-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(platform::PhysicalFileSystem().MakeDirectory(root, length));
    }

    ~EngineTagFolder() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    bool Write(StringView name, StringView text) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), name)) {
            return false;
        }

        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const platform::FileTransfer written = file.WriteAll(text.Data(), text.ByteCount());
        return static_cast<bool>(written.status) && static_cast<bool>(file.Close());
    }

    char root[160]{};
    usize length = 0;
    bool created = false;
};

} // namespace

TEST(Engine_TagDictionaryFromFoldersLentToWorlds) {
    SystemAllocator allocator;
    EngineTagFolder folder;
    REQUIRE(folder.created);
    REQUIRE(folder.Write("Game.json5",
                         R"({ tags: [ { name: "Status.Stunned" }, { name: "Team.Red" } ] })"));
    StringBuilder<192> missing(allocator);
    REQUIRE(missing.TryAppendFormat("{}/Missing", folder.View()));
    const StringView directories[] = {folder.View(), missing.View()};

    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.tagDirectories = Span<const StringView>(directories);
    Engine engine(allocator);
    REQUIRE(engine.Initialize(config));
    const tags::TagDictionary& dictionary = engine.Tags();
    CHECK(dictionary.Find("Status.Stunned").IsValid());
    CHECK(dictionary.Find("Team.Red").IsValid());
    CHECK(!dictionary.IsExplicit(dictionary.Find("Status")));

    auto world = engine.CreateWorld({});
    REQUIRE(world);
    CHECK(world.Value()->Tags() == &dictionary);

    tags::TagDictionary own(allocator);
    WorldCreateDesc desc;
    desc.tags = &own;
    auto custom = engine.CreateWorld(desc);
    REQUIRE(custom);
    CHECK(custom.Value()->Tags() == &own);

    REQUIRE(engine.Shutdown());
}

TEST(Engine_TagDictionaryErrorsFailInitialize) {
    SystemAllocator allocator;
    EngineTagFolder folder;
    REQUIRE(folder.created);
    REQUIRE(folder.Write("Broken.json5", R"({ tags: [ { name: "Bad..Name" } ] })"));
    const StringView directories[] = {folder.View()};

    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.tagDirectories = Span<const StringView>(directories);
    Engine engine(allocator);
    const auto initialized = engine.Initialize(config);
    REQUIRE(!initialized);
    CHECK(initialized.Error() == ErrorCode::InvalidArgument);

    // 원천을 고치면 같은 설정으로 다시 초기화된다.
    REQUIRE(folder.Write("Broken.json5", R"({ tags: [ { name: "Good.Name" } ] })"));
    Engine fixed(allocator);
    REQUIRE(fixed.Initialize(config));
    CHECK(fixed.Tags().Find("Good.Name").IsValid());
    REQUIRE(fixed.Shutdown());
}

} // namespace engine_tag_tests_file
