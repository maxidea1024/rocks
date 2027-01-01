#include "ProjectTestTree.h"

#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Projects/EnabledPluginSet.h>
#include <Projects/PluginCatalog.h>
#include <Projects/ProjectDescriptor.h>
#include <TestSupport/Test.h>

// C# Rocks.Build.Tests(묶음 descriptors)와 함께 읽는 플러그인 해석 fixture 시험이다(Docs/Design/
// RocksStrata 30.4절 5): 저장소 뿌리(작업 폴더)의
// Programs/Rocks.Build.Tests/Data/PluginResolution을 그 자리에서 읽어, 경우마다 켠 플러그인(의존
// 순서)과 모듈 있는 플러그인(이름 순) 또는 오류 문장 일부가 C#과 같은지 본다. 대조
// 문장(DescribeDifference)도 fixture 프로젝트로 본다.
using namespace rocks;

namespace plugin_resolution_fixture_tests_file {

namespace {

constexpr StringView FixtureRoot = "Programs/Rocks.Build.Tests/Data/PluginResolution";
// fixture 경우 하나의 타깃 참조 상한이다.
constexpr usize MaxFixtureTargetPlugins = 8;

// names(enum 이름 표)에서 text의 index다(없으면 IndexNone).
template <usize Count>
usize NameIndex(const StringView (&names)[Count], StringView text) noexcept {
    for (usize index = 0; index < Count; ++index) {
        if (names[index] == text) {
            return index;
        }
    }

    return IndexNone;
}

// 기대 이름 배열(JSON)과 actual(이름 목록)이 순서까지 같은가다.
bool SameNames(JsonValue expected, const StringView* actual, usize count) noexcept {
    if (!expected.IsArray() || expected.Size() != count) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        if (!expected.At(index).IsString() || expected.At(index).GetString() != actual[index]) {
            return false;
        }
    }

    return true;
}

// "fixture case <이름>: <내용>"으로 실패를 기록한다.
void RecordCaseFailure(StringView name, StringView detail, int line) noexcept {
    char text[1280];
    FixedStringBuilder builder{Span<char>(text, sizeof(text) - 1)};
    (void)builder.TryAppendFormat("fixture case {}: {}", name, detail);
    text[builder.ByteCount()] = '\0';
    test::RecordFailure(text, __FILE__, line);
}

// fixture의 경우 하나를 읽어 두는 곳이다.
struct FixtureProject {
    ProjectDescriptor project;
    PluginCatalog catalog;
};

// name 프로젝트와 그 카탈로그(엔진 플러그인 + 프로젝트 Plugins)를 읽는다.
bool LoadFixtureProject(StringView name, FixtureProject& out) noexcept {
    char projectPath[256];
    FixedStringBuilder projectText{Span<char>(projectPath)};
    char engineRoot[256];
    FixedStringBuilder engineText{Span<char>(engineRoot)};
    char projectRoot[256];
    FixedStringBuilder projectRootText{Span<char>(projectRoot)};
    if (!projectText.TryAppendFormat("{}/Projects/{}/{}.rocksproject", FixtureRoot, name, name) ||
        !engineText.TryAppendFormat("{}/Engine/Plugins", FixtureRoot) ||
        !projectRootText.TryAppendFormat("{}/Projects/{}/Plugins", FixtureRoot, name)) {
        return false;
    }

    const StringView engineRoots[] = {engineText.View()};
    return out.project.TryRead(projectText.View()).IsOk() &&
           out.catalog.TryDiscover(Span<const StringView>(engineRoots), projectRootText.View())
               .IsOk();
}

} // namespace

TEST(PluginResolution_SharedFixtureMatchesCSharp) {
    SystemAllocator allocator;
    char casesPath[256];
    FixedStringBuilder casesText{Span<char>(casesPath)};
    REQUIRE(casesText.TryAppendFormat("{}/Cases.json", FixtureRoot));
    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), casesText.View(), 1024 * 1024, bytes,
                          existed));
    // 저장소 뿌리에서 실행해야 한다(없으면 조용히 건너뛰지 않고 실패한다).
    REQUIRE(existed);
    JsonDocument document(allocator);
    REQUIRE(document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()))
                .Succeeded());
    const JsonValue cases = document.Root().Find("cases");
    REQUIRE(cases.IsArray() && cases.Size() != 0);

    for (usize caseIndex = 0; caseIndex < cases.Size(); ++caseIndex) {
        const JsonValue test = cases.At(caseIndex);
        const StringView name = test.Find("name").GetString();
        FixtureProject fixture;
        if (!LoadFixtureProject(test.Find("project").GetString(), fixture)) {
            RecordCaseFailure(name, "could not read the fixture project", __LINE__);
            continue;
        }

        PluginReference targetPlugins[MaxFixtureTargetPlugins];
        usize targetCount = 0;
        const JsonValue references = test.Find("targetPlugins");
        for (usize index = 0; index < references.Size(); ++index) {
            REQUIRE(targetCount < MaxFixtureTargetPlugins);
            targetPlugins[targetCount++] =
                PluginReference{.name = references.At(index).Find("name").GetString(),
                                .enabled = references.At(index).Find("enabled").GetBool(),
                                .targets = {},
                                .platforms = {},
                                .configurations = {}};
        }

        const JsonValue context = test.Find("context");
        const usize target =
            NameIndex(DescriptorTargetTypeNames, context.Find("target").GetString());
        const usize platform =
            NameIndex(DescriptorPlatformNames, context.Find("platform").GetString());
        const usize configuration =
            NameIndex(DescriptorConfigurationNames, context.Find("configuration").GetString());
        REQUIRE(target != IndexNone && platform != IndexNone && configuration != IndexNone);
        const PluginResolveContext resolveContext{
            .targetType = static_cast<DescriptorTargetType>(target),
            .platform = static_cast<DescriptorPlatform>(platform),
            .configuration = static_cast<DescriptorConfiguration>(configuration)};

        EnabledPluginSet enabled;
        const Result<void> resolved = enabled.TryResolve(
            resolveContext, "Target", Span<const PluginReference>(targetPlugins, targetCount),
            fixture.project, fixture.catalog);
        const JsonValue error = test.Find("error");
        if (error.IsValid()) {
            const bool matched =
                !resolved && resolved.Error() == ErrorCode::CorruptData &&
                enabled.ErrorText().Contains(error.GetString(), StringComparison::CaseSensitive);
            if (!matched) {
                RecordCaseFailure(name, enabled.ErrorText(), __LINE__);
            }

            continue;
        }

        if (!resolved) {
            RecordCaseFailure(name, enabled.ErrorText(), __LINE__);
            continue;
        }

        StringView order[16];
        StringView built[16];
        usize builtCount = 0;
        REQUIRE(enabled.Count() <= 16);
        for (usize index = 0; index < enabled.Count(); ++index) {
            order[index] = enabled.At(index).Name();
        }

        // 모듈 있는 플러그인은 이름 순(catalog 순서)이다.
        for (usize plugin = 0; plugin < fixture.catalog.Count(); ++plugin) {
            for (usize index = 0; index < enabled.Count(); ++index) {
                if (enabled.CatalogIndex(index) == plugin && enabled.HasIncludedModules(index)) {
                    built[builtCount++] = fixture.catalog.At(plugin).Name();
                }
            }
        }

        if (!SameNames(test.Find("enabled"), order, enabled.Count()) ||
            !SameNames(test.Find("built"), built, builtCount)) {
            RecordCaseFailure(name, "enabled or built plugins differ from the fixture", __LINE__);
        }
    }
}

TEST(PluginResolution_DescribesDifferenceWithTheBuild) {
    FixtureProject fixture;
    REQUIRE(LoadFixtureProject("ProjectPlugins", fixture));
    // Origin: 엔진 플러그인과 프로젝트 플러그인을 구분한다.
    const usize water = fixture.catalog.Find("Water");
    const usize steam = fixture.catalog.Find("Steam");
    REQUIRE(water != IndexNone && steam != IndexNone);
    CHECK(fixture.catalog.OriginAt(water) == PluginOrigin::Project);
    CHECK(fixture.catalog.OriginAt(steam) == PluginOrigin::Engine);
    CHECK(fixture.catalog.Find("water") == IndexNone);

    EnabledPluginSet enabled;
    const PluginResolveContext context{.targetType = DescriptorTargetType::Editor,
                                       .platform = DescriptorPlatform::Windows,
                                       .configuration = DescriptorConfiguration::Development};
    REQUIRE(enabled.TryResolve(context, "ProjectPluginsEditor", Span<const PluginReference>(),
                               fixture.project, fixture.catalog));

    char message[512];
    const StringView same[] = {"Water", "Tools", "Steam", "Foam"};
    CHECK(enabled
              .DescribeDifference(Span<const StringView>(same), PluginDifference::Exact,
                                  Span<char>(message))
              .IsEmpty());
    const StringView stale[] = {"Water", "Zinc", "Steam", "Extra"};
    CHECK(enabled.DescribeDifference(Span<const StringView>(stale), PluginDifference::Exact,
                                     Span<char>(message)) ==
          StringView("Project plugins differ from the build (only in the build: Extra, Zinc; only "
                     "in the descriptors: Foam, Tools); rebuild the project"));
    CHECK(enabled.DescribeDifference(Span<const StringView>(stale),
                                     PluginDifference::DescriptorsOnly, Span<char>(message)) ==
          StringView("Project plugins differ from the build (only in the descriptors: Foam, "
                     "Tools); rebuild the project"));
    const StringView extra[] = {"Water", "Tools", "Steam", "Foam", "Art"};
    CHECK(enabled.DescribeDifference(Span<const StringView>(extra), PluginDifference::Exact,
                                     Span<char>(message)) ==
          StringView("Project plugins differ from the build (only in the build: Art); rebuild "
                     "the project"));
    CHECK(enabled
              .DescribeDifference(Span<const StringView>(extra), PluginDifference::DescriptorsOnly,
                                  Span<char>(message))
              .IsEmpty());

    // 실패한 해석은 비고 문장을 남긴다.
    const PluginReference ghost[] = {PluginReference{
        .name = "Ghost", .enabled = true, .targets = {}, .platforms = {}, .configurations = {}}};
    const Result<void> failed =
        enabled.TryResolve(context, "ProjectPluginsEditor", Span<const PluginReference>(ghost),
                           fixture.project, fixture.catalog);
    CHECK(!failed && failed.Error() == ErrorCode::CorruptData && enabled.Count() == 0);
    CHECK(enabled.ErrorText().Contains(
        "target 'ProjectPluginsEditor' or project references unknown plugin 'Ghost'.",
        StringComparison::CaseSensitive));
}

// 켜지 않은 엔진 플러그인 가운데 모듈이 있는 것만 이름 순으로 준다(BuildTargets 3.13절 — C#에 대응
// 없음). 프로젝트 플러그인은 꺼져 있어도 넣지 않는다.
TEST(PluginResolution_ListsDisabledEnginePlugins) {
    SystemAllocator allocator;
    const PluginResolveContext context{.targetType = DescriptorTargetType::Editor,
                                       .platform = DescriptorPlatform::Windows,
                                       .configuration = DescriptorConfiguration::Development};
    struct Case {
        StringView project;
        Span<const StringView> expected;
    };
    // Steam은 프로젝트가, Tools는 기본값이 켠다. Art와 Wrapper에는 모듈이 없다.
    static constexpr StringView Basic[] = {"Desktop", "EditorData", "Mobile", "Net", "ServerKit"};
    // Tools를 끄고 Steam도 적지 않았다.
    static constexpr StringView Disables[] = {"Desktop",   "EditorData", "Mobile", "Net",
                                              "ServerKit", "Steam",      "Tools"};
    const Case cases[] = {{"Basic", Span<const StringView>(Basic)},
                          {"Disables", Span<const StringView>(Disables)}};
    for (const Case& test : cases) {
        FixtureProject fixture;
        REQUIRE(LoadFixtureProject(test.project, fixture));
        EnabledPluginSet enabled;
        Array<const PluginDescriptor*> disabled(allocator);
        // 해석하기 전에는 아는 것이 없다.
        REQUIRE(enabled.AppendDisabledEnginePlugins(disabled));
        CHECK(disabled.IsEmpty());
        REQUIRE(enabled.TryResolve(context, "Editor", Span<const PluginReference>(),
                                   fixture.project, fixture.catalog));
        REQUIRE(enabled.AppendDisabledEnginePlugins(disabled));
        REQUIRE(disabled.Size() == test.expected.Size());
        for (usize index = 0; index < disabled.Size(); ++index) {
            CHECK(disabled[index]->Name() == test.expected[index]);
        }
    }

    FixtureProject fixture;
    REQUIRE(LoadFixtureProject("ProjectPlugins", fixture));
    EnabledPluginSet enabled;
    REQUIRE(enabled.TryResolve(context, "Editor", Span<const PluginReference>(), fixture.project,
                               fixture.catalog));
    Array<const PluginDescriptor*> disabled(allocator);
    REQUIRE(enabled.AppendDisabledEnginePlugins(disabled));
    for (const PluginDescriptor* plugin : disabled) {
        CHECK(fixture.catalog.OriginAt(fixture.catalog.Find(plugin->Name())) ==
              PluginOrigin::Engine);
    }

    // 타깃 참조가 켠 플러그인은 켜진 것이다. 실패한 해석은 아무것도 주지 않는다.
    const PluginReference target[] = {PluginReference{
        .name = "Desktop", .enabled = true, .targets = {}, .platforms = {}, .configurations = {}}};
    REQUIRE(enabled.TryResolve(context, "Editor", Span<const PluginReference>(target),
                               fixture.project, fixture.catalog));
    disabled.Clear();
    REQUIRE(enabled.AppendDisabledEnginePlugins(disabled));
    for (const PluginDescriptor* plugin : disabled) {
        CHECK(plugin->Name() != "Desktop");
    }

    const PluginReference ghost[] = {PluginReference{
        .name = "Ghost", .enabled = true, .targets = {}, .platforms = {}, .configurations = {}}};
    CHECK(!enabled.TryResolve(context, "Editor", Span<const PluginReference>(ghost),
                              fixture.project, fixture.catalog));
    disabled.Clear();
    REQUIRE(enabled.AppendDisabledEnginePlugins(disabled));
    CHECK(disabled.IsEmpty());
}

// 호스트 도구 문맥(C#에 대응 없음 — BuildTargets 3.10절 2항): targetPlatforms에 호스트가 없어도
// 풀리고, 다른 플랫폼 조건으로 꺼진 의존은 뺀다. 기술자가 끈 의존은 그대로 오류다.
TEST(PluginResolution_HostToolIgnoresShippingPlatforms) {
    projects_test::ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(tree.MakeDirectory("Game/Plugins/Upper"));
    REQUIRE(tree.MakeDirectory("Game/Plugins/Lower"));
    REQUIRE(tree.Write("Game/Plugins/Upper/Upper.rocksplugin",
                       "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                       "\"friendlyName\": \"Upper\", \"modules\": [ { \"name\": \"Upper\", "
                       "\"type\": \"Runtime\" } ], \"plugins\": [ { \"name\": \"Lower\", "
                       "\"enabled\": true } ] }"));
    REQUIRE(tree.Write("Game/Plugins/Lower/Lower.rocksplugin",
                       "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                       "\"friendlyName\": \"Lower\", \"modules\": [ { \"name\": \"Lower\", "
                       "\"type\": \"Runtime\" } ] }"));
    char pluginsPath[256];
    FixedStringBuilder pluginsText{Span<char>(pluginsPath)};
    REQUIRE(pluginsText.TryAppendFormat("{}/Game/Plugins", tree.Root()));
    char projectPath[256];
    FixedStringBuilder projectText{Span<char>(projectPath)};
    REQUIRE(projectText.TryAppendFormat("{}/Game/Game.rocksproject", tree.Root()));
    PluginCatalog catalog;
    REQUIRE(catalog.TryDiscover(Span<const StringView>(), pluginsText.View()));

    PluginResolveContext build{.targetType = DescriptorTargetType::Editor,
                               .platform = DescriptorPlatform::Windows,
                               .configuration = DescriptorConfiguration::Development};
    PluginResolveContext tool = build;
    tool.hostTool = true;
    EnabledPluginSet enabled;

    REQUIRE(tree.Write("Game/Game.rocksproject",
                       "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"targetPlatforms\": [ "
                       "\"Android\" ], \"plugins\": "
                       "[ { \"name\": \"Upper\", \"enabled\": true }, { \"name\": \"Lower\", "
                       "\"enabled\": true, \"platforms\": [ \"Android\" ] } ] }"));
    {
        ProjectDescriptor project;
        REQUIRE(project.TryRead(projectText.View()));
        CHECK(!enabled.TryResolve(build, "GameEditor", Span<const PluginReference>(), project,
                                  catalog));
        CHECK(enabled.ErrorText().Contains("does not target Windows"));
        REQUIRE(enabled.TryResolve(tool, "GameEditor", Span<const PluginReference>(), project,
                                   catalog));
        REQUIRE(enabled.Count() == 1);
        CHECK(enabled.At(0).Name() == "Upper");
    }

    REQUIRE(tree.Write(
        "Game/Game.rocksproject",
        "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { \"name\": \"Upper\", "
        "\"enabled\": true }, { \"name\": \"Lower\", \"enabled\": false } ] }"));
    ProjectDescriptor disabled;
    REQUIRE(disabled.TryRead(projectText.View()));
    CHECK(
        !enabled.TryResolve(tool, "GameEditor", Span<const PluginReference>(), disabled, catalog));
    CHECK(enabled.ErrorText().Contains("requires 'Lower'"));
}

} // namespace plugin_resolution_fixture_tests_file
