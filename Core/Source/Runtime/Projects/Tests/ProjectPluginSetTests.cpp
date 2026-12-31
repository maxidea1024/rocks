#include "ProjectTestTree.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Projects/ProjectPluginSet.h>
#include <TestSupport/Test.h>

// 프로젝트가 켠 플러그인 목록 시험이다(Docs/Design/ModularGameplay 6.1절): 프로젝트 없는 실행, 받은
// 폴더만 보는 규칙, 의존 순서와 출처와 폴더, 문맥마다 다시 하는 해석, 실패 이유. 켜는 규칙 자체는
// PluginResolutionFixture 시험이 본다.
using namespace rocks;
using namespace rocks::projects_test;

namespace project_plugin_set_tests_file {

namespace {

constexpr PluginResolveContext GameContext{.targetType = DescriptorTargetType::Game,
                                           .platform = DescriptorPlatform::Windows,
                                           .configuration = DescriptorConfiguration::Development};
constexpr PluginResolveContext ServerContext{.targetType = DescriptorTargetType::Server,
                                             .platform = DescriptorPlatform::Windows,
                                             .configuration = DescriptorConfiguration::Development};

// <relative>/<name> 폴더에 플러그인 기술자를 쓴다. extra는 필수 필드 뒤에 붙는 필드다.
bool WriteSetPlugin(const ProjectTestTree& tree, StringView relative, StringView name,
                    StringView extra) noexcept {
    char folder[192];
    FixedStringBuilder folderText{Span<char>(folder)};
    char file[256];
    FixedStringBuilder fileText{Span<char>(file)};
    char body[512];
    FixedStringBuilder bodyText{Span<char>(body)};
    return folderText.TryAppendFormat("{}/{}", relative, name) &&
           fileText.TryAppendFormat("{}/{}.rocksplugin", folderText.View(), name) &&
           bodyText.TryAppendFormat("{{\"fileVersion\": 1, \"version\": 1, \"versionName\": "
                                    "\"1\", \"friendlyName\": \"{}\"{}}}",
                                    name, extra) &&
           tree.MakeDirectory(folderText.View()) && tree.Write(fileText.View(), bodyText.View());
}

// <root>/<relative> 경로다.
struct SetPath {
    SetPath(const ProjectTestTree& tree, StringView relative) noexcept {
        FixedStringBuilder text{Span<char>(chars)};
        (void)text.TryAppendFormat("{}/{}", tree.Root(), relative);
        count = text.ByteCount();
    }

    StringView View() const noexcept {
        return StringView(chars, count);
    }

    char chars[256]{};
    usize count = 0;
};

// Shop 프로젝트와 플러그인 셋이다: Shop은 Fishing을 늘, Boats를 서버에서만 켠다. Fishing은 엔진의
// Water에 기댄다.
bool WriteShop(const ProjectTestTree& tree) noexcept {
    return tree.MakeDirectory("Shop/Plugins") && tree.MakeDirectory("Engine/Plugins") &&
           tree.Write("Shop/Shop.rocksproject",
                      R"({ "fileVersion": 1, "engineVersion": "0.1", "targetPlatforms": ["Windows"],
                           "plugins": [ { "name": "Fishing", "enabled": true },
                                        { "name": "Boats", "enabled": true, "targets": ["Server"] } ] })") &&
           WriteSetPlugin(tree, "Engine/Plugins", "Water", "") &&
           WriteSetPlugin(tree, "Shop/Plugins", "Fishing",
                          R"(, "plugins": [ { "name": "Water", "enabled": true } ])") &&
           WriteSetPlugin(tree, "Shop/Plugins", "Boats", "") &&
           WriteSetPlugin(tree, "Shop/Plugins", "Unused", "");
}

} // namespace

TEST(ProjectPluginSet_WithoutAProjectIsEmpty) {
    ProjectPluginSet plugins;
    CHECK(plugins.Count() == 0);
    // 읽기 전의 해석도 빈 목록이다.
    CHECK(plugins.Resolve(GameContext));
    REQUIRE(plugins.Load(StringView(), StringView()));
    REQUIRE(plugins.Resolve(MakePluginContext(DescriptorTargetType::Server)));
    CHECK(plugins.Count() == 0 && plugins.Catalog().Count() == 0);
    CHECK(plugins.TargetType() == DescriptorTargetType::Server);
    CHECK(plugins.ErrorText().IsEmpty());
}

TEST(ProjectPluginSet_ListsEnabledPluginsInDependencyOrder) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(WriteShop(tree));
    const SetPath shop(tree, "Shop");
    const SetPath engine(tree, "Engine");
    ProjectPluginSet plugins;
    REQUIRE(plugins.Load(shop.View(), engine.View()));
    CHECK(plugins.Catalog().Count() == 4);
    CHECK(plugins.Count() == 0);

    REQUIRE(plugins.Resolve(GameContext));
    REQUIRE(plugins.Count() == 2);
    CHECK(plugins.At(0).Name() == StringView("Water"));
    CHECK(plugins.At(1).Name() == StringView("Fishing"));
    CHECK(plugins.OriginAt(0) == PluginOrigin::Engine);
    CHECK(plugins.OriginAt(1) == PluginOrigin::Project);

    SystemAllocator allocator;
    Array<StringView> directories(allocator);
    REQUIRE(plugins.AppendDirectories(directories));
    REQUIRE(directories.Size() == 2);
    CHECK(directories[0].EndsWith("Engine/Plugins/Water", StringComparison::CaseSensitive));
    CHECK(directories[1].EndsWith("Shop/Plugins/Fishing", StringComparison::CaseSensitive));
    // 뒤에 더한다.
    REQUIRE(plugins.AppendDirectories(directories));
    CHECK(directories.Size() == 4);

    // 문맥을 바꿔 다시 해석하면 목록이 바뀐다.
    CHECK(plugins.TargetType() == DescriptorTargetType::Game);
    REQUIRE(plugins.Resolve(ServerContext));
    REQUIRE(plugins.Count() == 3);
    CHECK(plugins.TargetType() == DescriptorTargetType::Server);
    bool boats = false;
    for (usize index = 0; index < plugins.Count(); ++index) {
        boats = boats || plugins.At(index).Name() == StringView("Boats");
    }

    CHECK(boats);
    REQUIRE(plugins.Resolve(GameContext));
    CHECK(plugins.Count() == 2);
}

TEST(ProjectPluginSet_LoadsOnceFromTheExactFolder) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(WriteShop(tree));
    REQUIRE(tree.MakeDirectory("Shop/Content/Maps"));
    const SetPath shop(tree, "Shop");
    const SetPath inside(tree, "Shop/Content/Maps");
    const SetPath engine(tree, "Engine");
    ProjectPluginSet plugins;
    // 프로젝트 안쪽 폴더에서 위로 올라가 찾지 않는다. 실패한 읽기는 다시 부를 수 있다.
    CHECK(plugins.Load(inside.View(), engine.View()).Error() == ErrorCode::NotFound);
    CHECK(plugins.ErrorText().StartsWith(inside.View(), StringComparison::CaseSensitive));
    REQUIRE(plugins.Load(shop.View(), engine.View()));
    CHECK(plugins.ErrorText().IsEmpty());
    CHECK(plugins.Load(shop.View(), engine.View()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(plugins.Resolve(GameContext));
    CHECK(plugins.Count() == 2);
}

TEST(ProjectPluginSet_ReportsDescriptorErrors) {
    {
        ProjectTestTree tree;
        REQUIRE(tree.ready);
        REQUIRE(WriteShop(tree));
        REQUIRE(tree.Write("Shop/Plugins/Boats/Boats.rocksplugin", "{ broken"));
        const SetPath shop(tree, "Shop");
        ProjectPluginSet plugins;
        CHECK(plugins.Load(shop.View(), StringView()).Error() == ErrorCode::CorruptData);
        CHECK(plugins.ErrorText().Contains("Boats.rocksplugin", StringComparison::CaseSensitive));
        CHECK(plugins.Count() == 0);
    }

    // 엔진 폴더가 없으면 Fishing이 기대는 Water를 찾지 못한다. 앞의 결과는 남지 않는다.
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(WriteShop(tree));
    const SetPath shop(tree, "Shop");
    ProjectPluginSet plugins;
    REQUIRE(plugins.Load(shop.View(), StringView()));
    CHECK(!plugins.Resolve(GameContext));
    CHECK(plugins.Count() == 0);
    CHECK(plugins.ErrorText().Contains("Water", StringComparison::CaseSensitive));
}

TEST(ProjectPluginSet_Contexts) {
    constexpr PluginResolveContext server = MakePluginContext(DescriptorTargetType::Server);
    static_assert(server.targetType == DescriptorTargetType::Server && !server.hostTool);
    constexpr PluginResolveContext tool = MakeToolPluginContext();
    static_assert(tool.targetType == DescriptorTargetType::Editor && tool.hostTool);
    CHECK(tool.platform == server.platform && tool.configuration == server.configuration);
}

// UncookedOnly 모듈은 에디터 문맥에만 들어간다. Developer와 달리 Debug 게임에도 없다.
TEST(ProjectPluginSet_UncookedOnlyModules) {
    ModuleDescriptor nodes;
    nodes.type = DescriptorModuleType::UncookedOnly;
    CHECK(EnabledPluginSet::IncludesModule(nodes, MakeToolPluginContext()));
    PluginResolveContext game = MakePluginContext(DescriptorTargetType::Game);
    game.configuration = DescriptorConfiguration::Debug;
    CHECK(!EnabledPluginSet::IncludesModule(nodes, game));
    CHECK(
        !EnabledPluginSet::IncludesModule(nodes, MakePluginContext(DescriptorTargetType::Server)));
    CHECK(
        !EnabledPluginSet::IncludesModule(nodes, MakePluginContext(DescriptorTargetType::Client)));
    ModuleDescriptor tools;
    tools.type = DescriptorModuleType::Developer;
    CHECK(EnabledPluginSet::IncludesModule(tools, game));
}

} // namespace project_plugin_set_tests_file
