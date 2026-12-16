#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Tags/NativeTag.h>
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

namespace {

// 바깥 사전 계약 위반 Error를 센다(계약 위반은 크게 — 원인 로그 확인).
class EngineTagErrorSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        // 계약 위반 원인만 센다(초기화 실패 Error "Engine initialization failed"는 따로 하나 더
        // 남는다).
        if (event.level == LogLevel::Error && event.category == "Engine" &&
            event.messageTemplate.Contains("EngineConfig::sharedTags",
                                           StringComparison::CaseSensitive)) {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 errors = 0;
};

// 시험 사전의 C++ 선언 결합을 범위 끝에서 푼다(REQUIRE로 일찍 끝나도 전역 결합 목록에 해제된
// 사전이 남지 않게).
struct EngineTagBindGuard {
    explicit EngineTagBindGuard(const tags::TagDictionary& dictionary) noexcept
        : dictionary(dictionary), bound(tags::BindNativeTags(dictionary).bound) {
    }

    ~EngineTagBindGuard() noexcept {
        tags::UnbindNativeTags(dictionary);
    }

    const tags::TagDictionary& dictionary;
    bool bound = false;
};

} // namespace

// 바깥 사전(TagDictionary 7절 바깥 사전, RocksStrata 40.12절 SN1b): Engine이 빌드·결합하지 않고
// Tags()·World 기본 사전으로 빌리며 Shutdown이 결합을 풀지 않는다. 결합하지 않은 사전, 원천
// 폴더·파일 시스템과 함께 준 사전은 Error 뒤 InvalidArgument다.
TEST(Engine_SharedTagDictionaryIsBorrowed) {
    SystemAllocator allocator;
    tags::TagDictionaryBuilder builder(allocator);
    REQUIRE(builder.TryAddRegisteredNatives());
    REQUIRE(builder.TryAddText(R"({ tags: [ { name: "Shared.Only" } ] })", "Shared.json5"));
    tags::TagDictionary shared(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(builder.TryBuild(shared, report));

    EngineTagErrorSink sink;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Trace;
    LogSystem logs(allocator, logConfig);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    LogInstallScope installed(logs);

    // 결합하지 않은 사전은 거부한다.
    {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.sharedTags = &shared;
        Engine engine(allocator);
        CHECK(engine.Initialize(config).Error() == ErrorCode::InvalidArgument);
        CHECK(!tags::IsNativeTagsBound(shared));
        (void)logs.Pump();
        CHECK(sink.errors == 1);
    }

    EngineTagBindGuard guard(shared);
    REQUIRE(guard.bound);
    {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.sharedTags = &shared;
        Engine engine(allocator);
        REQUIRE(engine.Initialize(config));
        CHECK(&engine.Tags() == &shared);
        CHECK(engine.Tags().Find("Shared.Only").IsValid());
        auto world = engine.CreateWorld({});
        REQUIRE(world);
        CHECK(world.Value()->Tags() == &shared);
        REQUIRE(engine.Shutdown());
        CHECK(tags::IsNativeTagsBound(shared));
    }

    // 원천 폴더나 그 파일 시스템과 함께 주면 원천이 둘이다.
    {
        EngineTagFolder folder;
        REQUIRE(folder.created);
        const StringView directories[] = {folder.View()};
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.sharedTags = &shared;
        config.tagDirectories = Span<const StringView>(directories);
        Engine engine(allocator);
        CHECK(engine.Initialize(config).Error() == ErrorCode::InvalidArgument);
    }

    {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.sharedTags = &shared;
        config.tagFiles = &platform::PhysicalFileSystem();
        Engine engine(allocator);
        CHECK(engine.Initialize(config).Error() == ErrorCode::InvalidArgument);
    }

    (void)logs.Pump();
    CHECK(sink.errors == 3);
    CHECK(tags::IsNativeTagsBound(shared));
}

} // namespace engine_tag_tests_file
