#include "ProjectTestTree.h"

#include <Core/Text/StringBuilder.h>
#include <Projects/PluginDescriptor.h>
#include <TestSupport/Test.h>

// 플러그인 기술자 읽기 시험이다(Docs/Design/RocksStrata 30.4절 5, ST7b2b): 모든 키의 양성·생략
// 기본값, 폴더 이름 대조, 필수 키·값 위반, 의존 참조 규칙(조건 키·enabled false 거부), 지원 플랫폼
// 목록 위반. 문장은 C# DescriptorReader.ReadPlugin과 같다.
using namespace rocks;
using namespace rocks::projects_test;

namespace plugin_descriptor_tests_file {

namespace {

// tree 아래 <folder>/<file> 기술자를 text로 쓰고 읽는다.
Result<void> WriteAndRead(const ProjectTestTree& tree, StringView folder, StringView file,
                          StringView text, PluginDescriptor& plugin) noexcept {
    char relative[256];
    FixedStringBuilder relativeText{Span<char>(relative)};
    if (!tree.MakeDirectory(folder) || !relativeText.TryAppendFormat("{}/{}", folder, file) ||
        !tree.Write(relativeText.View(), text)) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    char path[512];
    FixedStringBuilder pathText{Span<char>(path)};
    if (!pathText.TryAppendFormat("{}/{}", tree.Root(), relativeText.View())) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    return plugin.TryRead(pathText.View());
}

constexpr StringView MinimalPlugin =
    "{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", \"friendlyName\": \"Water\"}";

} // namespace

TEST(PluginDescriptor_ReadsEveryKey) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    PluginDescriptor plugin;
    REQUIRE(WriteAndRead(
        tree, "Plugins/Water", "Water.rocksplugin",
        "{\"fileVersion\": 1, \"version\": 3, \"versionName\": \"3.0\", \"friendlyName\": "
        "\"Water Tools\", \"description\": \"Rivers\", \"category\": \"World\", "
        "\"enabledByDefault\": true, \"modules\": [{\"name\": \"WaterRuntime\", \"type\": "
        "\"Runtime\"}, {\"name\": \"WaterEditor\", \"type\": \"Editor\", \"loadingPhase\": "
        "\"PostEngineInit\"}], \"plugins\": [{\"name\": \"Physics\", \"enabled\": true}], "
        "\"platforms\": [\"Windows\", \"Android\"]}",
        plugin));
    CHECK(plugin.ErrorText().IsEmpty());
    CHECK(plugin.Name() == StringView("Water") && plugin.Version() == 3);
    CHECK(plugin.VersionName() == StringView("3.0") &&
          plugin.FriendlyName() == StringView("Water Tools"));
    CHECK(plugin.Description() == StringView("Rivers") && plugin.Category() == StringView("World"));
    CHECK(plugin.EnabledByDefault());
    REQUIRE(plugin.ModuleCount() == 2);
    CHECK(plugin.Module(1).name == StringView("WaterEditor") &&
          plugin.Module(1).type == DescriptorModuleType::Editor &&
          plugin.Module(1).loadingPhase == DescriptorLoadingPhase::PostEngineInit);
    REQUIRE(plugin.DependencyCount() == 1);
    CHECK(plugin.Dependency(0).name == StringView("Physics") && plugin.Dependency(0).enabled &&
          !plugin.Dependency(0).HasConditions());
    CHECK(plugin.Platforms().listed && plugin.Platforms().Contains(DescriptorPlatform::Android) &&
          !plugin.Platforms().Contains(DescriptorPlatform::MacOS));

    // 생략한 키의 기본값이다(64글자 이름은 받는다).
    constexpr StringView Longest =
        "A123456789012345678901234567890123456789012345678901234567890123";
    char folder[96];
    FixedStringBuilder folderText{Span<char>(folder)};
    REQUIRE(folderText.TryAppendFormat("Plugins/{}", Longest));
    char file[96];
    FixedStringBuilder fileText{Span<char>(file)};
    REQUIRE(fileText.TryAppendFormat("{}.rocksplugin", Longest));
    REQUIRE(WriteAndRead(tree, folderText.View(), fileText.View(), MinimalPlugin, plugin));
    CHECK(plugin.Name() == Longest && !plugin.EnabledByDefault());
    CHECK(plugin.ModuleCount() == 0 && plugin.DependencyCount() == 0);
    CHECK(plugin.Description().IsEmpty() && plugin.Category().IsEmpty());
    CHECK(!plugin.Platforms().listed && plugin.Platforms().Contains(DescriptorPlatform::IOS));
}

// 게임 기능(Docs/Design/ModularGameplay 5.1절): 네 상태를 읽고, 없으면 게임 기능이 아니며, 다시
// 읽으면 이전 값이 남지 않는다. initialState가 없거나 틀리면 오류다.
TEST(PluginDescriptor_GameFeature) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    PluginDescriptor plugin;
    REQUIRE(WriteAndRead(tree, "Plugins/Water", "Water.rocksplugin", MinimalPlugin, plugin));
    CHECK(!plugin.IsGameFeature());
    const auto readFeature = [&](StringView feature) noexcept {
        char text[384];
        FixedStringBuilder textBuilder{Span<char>(text)};
        (void)textBuilder.TryAppendFormat("{{\"fileVersion\": 1, \"version\": 1, \"versionName\": "
                                          "\"1\", \"friendlyName\": \"W\", \"gameFeature\": {}}}",
                                          feature);
        return WriteAndRead(tree, "Plugins/Water", "Water.rocksplugin", textBuilder.View(), plugin);
    };
    struct State {
        const char* text;
        DescriptorGameFeatureState state;
    };
    const State states[] = {
        {"{\"initialState\": \"Installed\"}", DescriptorGameFeatureState::Installed},
        {"{\"initialState\": \"Registered\"}", DescriptorGameFeatureState::Registered},
        {"{\"initialState\": \"Loaded\"}", DescriptorGameFeatureState::Loaded},
        {"{\"initialState\": \"Active\"}", DescriptorGameFeatureState::Active}};
    for (const State& state : states) {
        REQUIRE(readFeature(state.text));
        CHECK(plugin.IsGameFeature() && plugin.GameFeatureInitialState() == state.state);
    }

    // 실패한 읽기와 기능이 아닌 기술자의 읽기는 이전 값을 남기지 않는다.
    struct Bad {
        const char* text;
        const char* reason;
    };
    const Bad bads[] = {
        {"true", "gameFeature must be a JSON object."},
        {"{}", "'initialState' is required and must be a non-empty string."},
        {"{\"initialState\": \"active\"}",
         "'initialState' value 'active' is not one of: Installed, Registered, Loaded, Active."},
        {"{\"initialState\": \"Active\", \"autoLoad\": true}",
         "unknown gameFeature field 'autoLoad'."}};
    for (const Bad& bad : bads) {
        const Result<void> read = readFeature(bad.text);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
        CHECK(plugin.ErrorText().Contains(bad.reason, StringComparison::CaseSensitive));
        CHECK(!plugin.IsGameFeature());
    }

    REQUIRE(readFeature("{\"initialState\": \"Active\"}"));
    REQUIRE(WriteAndRead(tree, "Plugins/Water", "Water.rocksplugin", MinimalPlugin, plugin));
    CHECK(!plugin.IsGameFeature());
}

TEST(PluginDescriptor_RejectsBadNamesAndContent) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    PluginDescriptor plugin;

    // 파일 이름은 폴더 이름과 같아야 한다(대소문자 구분).
    Result<void> read =
        WriteAndRead(tree, "Plugins/Ocean", "Water.rocksplugin", MinimalPlugin, plugin);
    CHECK(!read && read.Error() == ErrorCode::CorruptData);
    CHECK(plugin.ErrorText().Contains("plugin descriptor name 'Water' must match its folder "
                                      "'Ocean'.",
                                      StringComparison::CaseSensitive));
    read = WriteAndRead(tree, "Plugins/water", "Water.rocksplugin", MinimalPlugin, plugin);
    CHECK(!read && plugin.ErrorText().Contains("must match its folder 'water'",
                                               StringComparison::CaseSensitive));
    read = WriteAndRead(tree, "Plugins/Water", "Water.uplugin", MinimalPlugin, plugin);
    CHECK(!read && plugin.ErrorText().Contains("descriptor file must end with '.rocksplugin'.",
                                               StringComparison::CaseSensitive));

    struct Case {
        const char* text;
        const char* reason;
    };
    const Case cases[] = {
        {"{\"fileVersion\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\"}",
         "'version' is required."},
        {"{\"fileVersion\": 1, \"version\": 0, \"versionName\": \"1\", \"friendlyName\": \"W\"}",
         "version must be 1 or greater."},
        {"{\"fileVersion\": 1, \"version\": 4294967296, \"versionName\": \"1\", "
         "\"friendlyName\": \"W\"}",
         "'version' must be an integer."},
        {"{\"fileVersion\": 1, \"version\": 1, \"friendlyName\": \"W\"}",
         "'versionName' is required and must be a non-empty string."},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": "
         "\"\xE3\x80\x80\"}",
         "'friendlyName' is required and must be a non-empty string."},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\", "
         "\"enabledByDefault\": 1}",
         "'enabledByDefault' must be true or false."},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\", "
         "\"targetPlatforms\": [\"Windows\"]}",
         "unknown plugin field 'targetPlatforms'."},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\", "
         "\"plugins\": [{\"name\": \"Physics\", \"enabled\": false}]}",
         "plugin dependency 'Physics' must have \"enabled\": true."},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\", "
         "\"plugins\": [{\"name\": \"Physics\", \"enabled\": true, \"targets\": [\"Game\"]}]}",
         "unknown plugin reference field 'targets'."},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\", "
         "\"platforms\": []}",
         "plugin 'platforms' must not be empty"},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\", "
         "\"platforms\": [\"Windows\", \"Windows\"]}",
         "plugin 'platforms' lists 'Windows' twice."},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\", "
         "\"platforms\": [\"windows\"]}",
         "unknown value 'windows' in plugin 'platforms'"},
        {"{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"W\", "
         "\"modules\": [{\"name\": \"Water\", \"type\": \"Program\"}]}",
         "'type' value 'Program' is not one of"},
    };
    for (const Case& test : cases) {
        REQUIRE(WriteAndRead(tree, "Plugins/Water", "Water.rocksplugin", MinimalPlugin, plugin));
        read = WriteAndRead(tree, "Plugins/Water", "Water.rocksplugin", test.text, plugin);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
        CHECK(plugin.Name().IsEmpty() && plugin.ModuleCount() == 0 &&
              plugin.DependencyCount() == 0);
        CHECK(plugin.ErrorText().Contains(test.reason, StringComparison::CaseSensitive));
        CHECK(plugin.ErrorText().Contains("Water.rocksplugin: ", StringComparison::CaseSensitive));
    }
}

} // namespace plugin_descriptor_tests_file
