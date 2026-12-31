#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/Shell/ShellMissingPlugins.h"

#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ToolPlugins.h>
#include <Core/Guid.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextContext.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Projects/ProjectPluginSet.h>
#include <TestSupport/Test.h>

// 레벨에서 뺀 타입의 플러그인을 알리는 시험이다(Docs/Design/BuildTargets 3.15절 BD63·BD64): 같은
// 플러그인의 타입은 하나로 묶고, 상태마다 글이 다르며, 주인이 없는 타입은 빠진다.
namespace shell_missing_plugins_tests_file {

using namespace rocks;
using editor::EditorNotifications;
using editor::MissingPlugin;
using editor::ShellMissingPlugins;

namespace {

constexpr StringView FernId = "10000000000000000000000000000001";
constexpr StringView MossId = "10000000000000000000000000000002";
constexpr StringView OldFernId = "10000000000000000000000000000003";
constexpr StringView GraphId = "20000000000000000000000000000001";
constexpr StringView UnknownId = "30000000000000000000000000000001";

const ModuleEntry& UnusedEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("Unused");
    return entry;
}

constexpr ModuleTableRow Rows[] = {
    {"Unused", &UnusedEntry, nullptr, 0, LoadingPhase::Default, false},
};

bool Write(Allocator& allocator, StringView folder, StringView name, StringView text) noexcept {
    auto path = TryFormat(allocator, "{}/{}", folder, name);
    platform::File file;
    return path &&
           platform::MakeDirectoryTree(platform::PhysicalFileSystem(), folder.Data(),
                                       folder.ByteCount()) &&
           file.Open(platform::PhysicalFileSystem(), path.Value().View().Data(),
                     path.Value().View().ByteCount(), platform::FileOpenMode::CreateAlways) &&
           file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
}

// name 플러그인과 그 모듈 하나(<name>Module)의 번호 파일을 쓴다.
bool WritePlugin(Allocator& allocator, StringView project, StringView name, StringView title,
                 StringView entries) noexcept {
    auto folder = TryFormat(allocator, "{}/Plugins/{}", project, name);
    auto source = TryFormat(allocator, "{}/Plugins/{}/Source/{}Module", project, name, name);
    auto descriptor = TryFormat(allocator, "{}.rocksplugin", name);
    auto identities = TryFormat(allocator, "{}Module.rocksids.json", name);
    auto descriptorText = TryFormat(
        allocator,
        "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", \"friendlyName\": "
        "\"{}\", \"modules\": [ {{ \"name\": \"{}Module\", \"type\": \"Runtime\" }} ] }}\n",
        title, name);
    return folder && source && descriptor && identities && descriptorText &&
           Write(allocator, folder.Value().View(), descriptor.Value().View(),
                 descriptorText.Value().View()) &&
           Write(allocator, source.Value().View(), identities.Value().View(), entries);
}

bool WriteProject(Allocator& allocator, StringView project) noexcept {
    return Write(allocator, project, "Forest.rocksproject",
                 "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ "
                 "{ \"name\": \"Graphs\", \"enabled\": true }, "
                 "{ \"name\": \"Plants\", \"enabled\": false } ] }\n") &&
           WritePlugin(allocator, project, "Plants", "Plants and Moss",
                       "{ \"schema\": 1, \"entries\": [ "
                       "{ \"kind\": \"type\", \"name\": \"rocks::FernPatch\", \"id\": "
                       "\"10000000000000000000000000000001\", \"retired\": false }, "
                       "{ \"kind\": \"type\", \"name\": \"rocks::MossPatch\", \"id\": "
                       "\"10000000000000000000000000000002\", \"retired\": false }, "
                       "{ \"kind\": \"type\", \"name\": \"rocks::OldFern\", \"id\": "
                       "\"10000000000000000000000000000003\", \"retired\": true } ] }\n") &&
           WritePlugin(allocator, project, "Graphs", "Graphs",
                       "{ \"schema\": 1, \"entries\": [ "
                       "{ \"kind\": \"type\", \"name\": \"rocks::TextureGraph\", \"id\": "
                       "\"20000000000000000000000000000001\", \"retired\": false } ] }\n");
}

TypeId Id(StringView text) noexcept {
    auto parsed = TryParseGuid(text);
    return parsed ? parsed.Value() : TypeId{};
}

bool TextIs(const Text& text, StringView expected) noexcept {
    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    return resolved && resolved.Value().value.View() == expected;
}

} // namespace

TEST(ShellMissingPlugins_GroupsTypesByPlugin) {
    SystemAllocator allocator;
    asset_database_test::TempProject root("shell-missing-plugins");
    REQUIRE(root.made);
    auto project = TryFormat(allocator, "{}/Project", root.Root());
    REQUIRE(project && WriteProject(allocator, project.Value().View()));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Value().View(), StringView()));
    ProjectPluginSet plugins;
    REQUIRE(ResolveToolPlugins(layout, plugins));
    CHECK(plugins.ProjectFile().Contains("Forest.rocksproject"));
    auto loader = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
    REQUIRE(loader);

    EditorNotifications notifications;
    ShellMissingPlugins missing(allocator, plugins, *loader.Value(), notifications);
    Array<MissingPlugin> found(allocator);
    REQUIRE(missing.Collect({}, found));
    CHECK(found.IsEmpty());

    const TypeId types[] = {Id(FernId), Id(UnknownId), Id(MossId), Id(OldFernId), Id(GraphId)};
    REQUIRE(missing.Collect(types, found));
    REQUIRE(found.Size() == 3);
    CHECK(found[0].owner.plugin == "Plants" && found[0].types == 2 &&
          found[0].owner.state == PluginTypeState::Disabled);
    CHECK(found[1].owner.plugin == "Plants" && found[1].types == 1 &&
          found[1].owner.state == PluginTypeState::Retired);
    CHECK(found[2].owner.plugin == "Graphs" && found[2].types == 1 &&
          found[2].owner.state == PluginTypeState::NotInBuild);

    CHECK(TextIs(missing.LevelText("Meadow", found[0]),
                 "Meadow needs the Plants and Moss plugin, which this project turns off. Turn it "
                 "on in Forest.rocksproject and restart the editor."));
    CHECK(TextIs(missing.LevelText("Meadow", found[1]),
                 "Meadow uses Old Fern, which the Plants and Moss plugin no longer has."));
    CHECK(TextIs(missing.LevelText("Meadow", found[2]),
                 "Meadow needs the Graphs plugin, which is not part of this editor build."));
}

} // namespace shell_missing_plugins_tests_file
