#include "ConfigTestSupport.h"

#include <Config/ConfigLoader.h>
#include <Platform/File.h>
#include <Platform/Thread.h>

// 폴더 하나를 묶음 하나로 넣는 LoadTaggedConfigFiles 시험이다(Docs/Design/ModularGameplay 7.1절):
// 프로젝트 층과의 순서, 플랫폼 폴더, 한 번에 빼기, 거부된 파일, 잘못된 인자.
using namespace rocks;
namespace config_tagged_file_tests_file {

using namespace rocks::config;
using namespace rocks::platform;
using namespace rocks::test::config;

namespace {

constexpr StringView FeatureTag = "Fishing";

// 프로젝트 설정과 기능 폴더 하나다. 기능 폴더에는 다른 플랫폼의 파일도 있다.
struct FeatureTree {
    bool Make() noexcept {
        return tree.Make() &&
               tree.Write("Game/Config/Render.json5",
                          R"({"RenderGraph": {"passes": ["project"], "maxPasses": 3}})") &&
               tree.Write("Fishing/Config/Render.json5",
                          R"({"RenderGraph": {"passes": {"$append": ["feature"]}}})") &&
               tree.Write("Fishing/Config/Mobile/Render.json5",
                          R"({"RenderGraph": {"passes": {"$append": ["mobile"]}}})") &&
               tree.Write(
                   "Fishing/Config/Android/Render.json5",
                   "// 기능\n{RenderGraph: {maxPasses: 7, passes: {$append: ['android',]}}}") &&
               tree.Write("Fishing/Config/Windows/Render.json5",
                          R"({"RenderGraph": {"maxPasses": 9}})");
    }

    ConfigContextOptions Options() noexcept {
        project = tree.Path(allocator, "Game");
        feature = tree.Path(allocator, "Fishing");
        ConfigContextOptions options;
        options.projectDir = project.View();
        options.platform = "Android";
        options.platformParents = Span<const StringView>(parents);
        return options;
    }

    SystemAllocator allocator;
    ScratchTree tree;
    String project{allocator};
    String feature{allocator};
    StringView parents[1] = {"Mobile"};
};

Result<uint32> Load(ConfigFixture& fixture, StringView directory) noexcept {
    return LoadTaggedConfigFiles(fixture.Context(), PhysicalFileSystem(), ConfigLayer::Feature,
                                 FeatureTag, directory);
}

struct ForeignLoad {
    ConfigContext* context = nullptr;
    StringView directory{};
    ErrorCode error = ErrorCode::None;
};

void LoadFromOtherThread(void* argument) noexcept {
    auto& call = *static_cast<ForeignLoad*>(argument);
    auto loaded = LoadTaggedConfigFiles(*call.context, PhysicalFileSystem(), ConfigLayer::Feature,
                                        FeatureTag, call.directory);
    call.error = loaded ? ErrorCode::None : loaded.Error();
}

} // namespace

// 기능의 값은 프로젝트 값을 이기고, 이 플랫폼의 파일이 공용 파일을 이긴다. 모두 한 태그라서 Unset
// 한 번에 프로젝트 값으로 돌아간다.
TEST(ConfigTaggedFiles_OverrideProjectUntilUnset) {
    FeatureTree tree;
    REQUIRE(tree.Make());
    ConfigFixture fixture(tree.Options());
    ConfigContext& context = fixture.Context();
    REQUIRE(LoadConfigFiles(context, PhysicalFileSystem()));
    auto added = Load(fixture, tree.feature.View());
    REQUIRE(added);
    CHECK(added.Value() == 3);
    REQUIRE(context.Sync());
    CHECK(JoinedEquals(fixture.Graph().passes, "project,feature,mobile,android"));
    CHECK(fixture.Graph().maxPasses == 7);

    Array<ConfigSourceRef> sources(tree.allocator);
    REQUIRE(context.GetSources("Render", "RenderGraph", "maxPasses", sources));
    REQUIRE(sources.Size() == 2);
    const String path = tree.tree.Path(tree.allocator, "Fishing/Config/Android/Render.json5");
    CHECK(sources[1].layer == ConfigLayer::Feature && sources[1].tag == FeatureTag);
    CHECK(sources[1].sourceName == path.View());

    REQUIRE(context.Unset(ConfigLayer::Feature, FeatureTag));
    REQUIRE(context.Sync());
    CHECK(JoinedEquals(fixture.Graph().passes, "project"));
    CHECK(fixture.Graph().maxPasses == 3);
}

// Config 폴더가 없으면 0이고 할 일도 남지 않는다.
TEST(ConfigTaggedFiles_NothingToLoad) {
    FeatureTree tree;
    REQUIRE(tree.Make());
    ConfigFixture fixture(tree.Options());
    const String empty = tree.tree.Path(tree.allocator, "Empty");
    auto added = Load(fixture, empty.View());
    REQUIRE(added);
    CHECK(added.Value() == 0);
    CHECK(!fixture.Context().HasPendingChanges());
}

// 파일 하나가 거부되면 받은 파일도 남지 않는다. 진단은 틀린 파일의 자리를 말한다.
TEST(ConfigTaggedFiles_RejectedFileKeepsNothing) {
    FeatureTree tree;
    REQUIRE(tree.Make());
    REQUIRE(tree.tree.Write("Fishing/Config/Game.json5", "{\n  \"Gameplay\": {\"livez\": 1}\n}"));
    ConfigFixture fixture(tree.Options());
    ConfigContext& context = fixture.Context();
    REQUIRE(LoadConfigFiles(context, PhysicalFileSystem()));
    auto added = Load(fixture, tree.feature.View());
    CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.HasDiagnostic(ConfigDiagnosticCode::FieldValue, 2, 25,
                                reflection_text::TextDiagnosticCode::UnknownProperty));
    const String bad = tree.tree.Path(tree.allocator, "Fishing/Config/Game.json5");
    CHECK(context.Diagnostics().Get(0).source == bad.View());
    REQUIRE(context.Sync());
    CHECK(JoinedEquals(fixture.Graph().passes, "project"));
    CHECK(fixture.Graph().maxPasses == 3);
}

// 틀린 인자는 읽을 파일이 없어도 알린다. 다른 스레드의 호출은 아무것도 넣지 않는다.
TEST(ConfigTaggedFiles_RejectsBadCalls) {
    FeatureTree tree;
    REQUIRE(tree.Make());
    ConfigFixture fixture(tree.Options());
    ConfigContext& context = fixture.Context();
    const StringView directory = tree.feature.View();
    const auto errorOf = [&](ConfigLayer layer, StringView tag, StringView from) noexcept {
        auto loaded = LoadTaggedConfigFiles(context, PhysicalFileSystem(), layer, tag, from);
        return loaded ? ErrorCode::None : loaded.Error();
    };
    CHECK(errorOf(ConfigLayer::Feature, "", directory) == ErrorCode::InvalidArgument);
    CHECK(errorOf(ConfigLayer::Feature, FeatureTag, "") == ErrorCode::InvalidArgument);
    CHECK(errorOf(ConfigLayer::User, FeatureTag, directory) == ErrorCode::InvalidArgument);
    CHECK(errorOf(ConfigLayer::Quality, FeatureTag, directory) == ErrorCode::InvalidArgument);
    CHECK(errorOf(ConfigLayer::CodeDefault, FeatureTag, directory) == ErrorCode::InvalidArgument);

    ForeignLoad call;
    call.context = &context;
    call.directory = directory;
    Thread thread;
    REQUIRE(thread.Start(&LoadFromOtherThread, &call) == ThreadStatus::Success);
    REQUIRE(thread.Join() == ThreadStatus::Success);
    CHECK(call.error == ErrorCode::WrongThread);
    CHECK(!context.HasPendingChanges());
}

} // namespace config_tagged_file_tests_file
