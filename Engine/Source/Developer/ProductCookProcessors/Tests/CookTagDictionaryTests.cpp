#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/CookTagDictionary.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionary.h>
#include <TestSupport/Test.h>

// 쿠킹 검사가 쓰는 태그 사전의 시험이다(Docs/Design/Abilities 3.6절): C++ 선언과 엔진·프로젝트·켜진
// 플러그인의 태그, 원본이나 플러그인이 틀렸을 때의 Error.
namespace rocks::test {
namespace {
namespace cook_tag_dictionary_tests_file {

ROCKS_DEFINE_TAG(CookTagNative, "Test.CookTags.Native");

constexpr StringView FishingPlugin = R"({ "name": "Fishing", "enabled": true })";

class CookTagErrorSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error) {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 errors = 0;
};

// 디스크의 엔진과 프로젝트다. 프로젝트에는 플러그인 Fishing과 Racing이 있다. 태그 파일이 있는
// 곳마다 태그 하나가 있다.
struct CookTagProject {
    explicit CookTagProject(const char* tag) noexcept
        : root(tag), layout(allocator), logs(allocator, LogConfig()),
          started(logs.AddSink(sink) && logs.Start()), installed(logs) {
        auto project = TryFormat(allocator, "{}/Project", root.Root());
        auto engine = TryFormat(allocator, "{}/Engine", root.Root());
        ready = started && root.made && project && engine && WriteProject(FishingPlugin) &&
                WriteTag("Engine", "Test.CookTags.Engine") &&
                WriteTag("Project", "Test.CookTags.Project") &&
                WritePlugin("Fishing", "Test.CookTags.Fishing") &&
                WritePlugin("Racing", "Test.CookTags.Racing") &&
                layout.Initialize(project.Value().View(), engine.Value().View());
    }

    static LogSystemConfig LogConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    // plugins는 기술자 `plugins` 배열의 안쪽이다.
    bool WriteProject(StringView plugins) noexcept {
        auto text = TryFormat(
            allocator, "{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{}] }}\n",
            plugins);
        return text && WriteText("Project", "Scene.rocksproject", text.Value().View());
    }

    bool WritePlugin(StringView name, StringView tag) noexcept {
        auto folder = TryFormat(allocator, "Project/Plugins/{}", name);
        auto file = TryFormat(allocator, "{}.rocksplugin", name);
        auto text = TryFormat(allocator,
                              "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                              "\"friendlyName\": \"{}\" }}\n",
                              name);
        return folder && file && text &&
               WriteText(folder.Value().View(), file.Value().View(), text.Value().View()) &&
               WriteTag(folder.Value().View(), tag);
    }

    // owner의 Config/Tags에 태그 하나를 쓴다.
    bool WriteTag(StringView owner, StringView tag) noexcept {
        auto text = TryFormat(allocator, "{{ tags: [ {{ name: \"{}\" }} ] }}\n", tag);
        return text && WriteTagText(owner, text.Value().View());
    }

    bool WriteTagText(StringView owner, StringView text) noexcept {
        auto folder = TryFormat(allocator, "{}/Config/Tags", owner);
        return folder && WriteText(folder.Value().View(), "Tags.json5", text);
    }

    bool WriteText(StringView folder, StringView name, StringView text) noexcept {
        auto directory = TryFormat(allocator, "{}/{}", root.Root(), folder);
        if (!directory || !platform::MakeDirectoryTree(platform::PhysicalFileSystem(),
                                                       directory.Value().View().Data(),
                                                       directory.Value().View().ByteCount())) {
            return false;
        }

        auto path = TryFormat(allocator, "{}/{}", directory.Value().View(), name);
        platform::File file;
        return path &&
               file.Open(platform::PhysicalFileSystem(), path.Value().View().Data(),
                         path.Value().View().ByteCount(), platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
    }

    // 지난 확인 뒤의 Error 수다.
    uint32 TakeErrors() noexcept {
        (void)logs.Pump();
        const uint32 taken = sink.errors;
        sink.errors = 0;
        return taken;
    }

    SystemAllocator allocator;
    asset_database_test::TempProject root;
    ProjectLayout layout;
    CookTagErrorSink sink;
    LogSystem logs;
    bool started;
    LogInstallScope installed;
    bool ready = false;
};

TEST(CookTagDictionary_ReadsTheSourcesOfTheProject) {
    CookTagProject project("cook-tags-sources");
    REQUIRE(project.ready);
    tags::TagDictionary dictionary(project.allocator);
    auto built = BuildCookTagDictionary(project.allocator, project.layout, dictionary);
    REQUIRE(built);
    CHECK(built.Value() && project.TakeErrors() == 0);
    for (const StringView name :
         {StringView("Test.CookTags.Native"), StringView("Test.CookTags.Engine"),
          StringView("Test.CookTags.Project"), StringView("Test.CookTags.Fishing")}) {
        CHECK(dictionary.Find(name).IsValid());
    }

    // 켜지 않은 플러그인의 태그는 게임에도 없다.
    CHECK(!dictionary.Find("Test.CookTags.Racing").IsValid());
}

TEST(CookTagDictionary_ReportsBrokenSources) {
    CookTagProject project("cook-tags-broken");
    REQUIRE(project.ready && project.WriteTagText("Project", "{ tags: ["));
    tags::TagDictionary dictionary(project.allocator);
    auto broken = BuildCookTagDictionary(project.allocator, project.layout, dictionary);
    REQUIRE(broken);
    CHECK(!broken.Value() && project.TakeErrors() == 1);

    REQUIRE(project.WriteTag("Project", "Test.CookTags.Project") &&
            project.WriteProject(R"({ "name": "Missing", "enabled": true })"));
    auto missing = BuildCookTagDictionary(project.allocator, project.layout, dictionary);
    REQUIRE(missing);
    CHECK(!missing.Value() && project.TakeErrors() == 1);

    REQUIRE(project.WriteProject(FishingPlugin));
    auto fixed = BuildCookTagDictionary(project.allocator, project.layout, dictionary);
    REQUIRE(fixed);
    CHECK(fixed.Value() && project.TakeErrors() == 0);
}

} // namespace cook_tag_dictionary_tests_file
} // namespace
} // namespace rocks::test
