#include "AssetDatabaseTestSupport.h"

#include <AssetDatabase/PluginTypeOwners.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ToolPlugins.h>
#include <Core/Guid.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringBuilder.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Projects/ProjectPluginSet.h>
#include <TestSupport/NFailAllocator.h>

// 플러그인 타입의 주인 찾기 시험이다(Docs/Design/BuildTargets 3.15절 BD63): 켠 것과 끈 것, 이 실행
// 파일에 없는 것, 지운 타입, 파일이 없거나 깨진 모듈, 할당 실패.
using namespace rocks;
namespace plugin_type_owners_tests_file {

namespace {

constexpr StringView GrassId = "10000000000000000000000000000001";
constexpr StringView OldGrassId = "10000000000000000000000000000002";
constexpr StringView GrassFieldId = "10000000000000000000000000000003";
constexpr StringView RemoteId = "10000000000000000000000000000004";
constexpr StringView GraphId = "20000000000000000000000000000001";
constexpr StringView UnknownId = "30000000000000000000000000000001";

const ModuleEntry& GrassEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("Grass");
    return entry;
}

constexpr ModuleTableRow Rows[] = {
    {"Grass", &GrassEntry, nullptr, 0, LoadingPhase::Default, false},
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

TypeId Id(StringView text) noexcept {
    auto parsed = TryParseGuid(text);
    return parsed ? parsed.Value() : TypeId{};
}

// Plants(켬: Grass는 링크됨, Remote는 링크되지 않음, Plain은 번호 파일 없음, Broken은 깨짐)와
// Graphs(끔, friendlyName 없음)가 있는 프로젝트를 만든다.
bool WriteProject(Allocator& allocator, StringView project) noexcept {
    auto plants = TryFormat(allocator, "{}/Plugins/Plants", project);
    auto graphs = TryFormat(allocator, "{}/Plugins/Graphs", project);
    auto grass = TryFormat(allocator, "{}/Plugins/Plants/Source/Grass", project);
    auto remote = TryFormat(allocator, "{}/Plugins/Plants/Source/Remote", project);
    auto broken = TryFormat(allocator, "{}/Plugins/Plants/Source/Broken", project);
    auto graph = TryFormat(allocator, "{}/Plugins/Graphs/Source/Graph", project);
    return plants && graphs && grass && remote && broken && graph &&
           Write(allocator, project, "Scene.rocksproject",
                 "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ "
                 "{ \"name\": \"Plants\", \"enabled\": true }, "
                 "{ \"name\": \"Graphs\", \"enabled\": false } ] }\n") &&
           Write(allocator, plants.Value().View(), "Plants.rocksplugin",
                 "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                 "\"friendlyName\": \"Plants and Grass\", \"modules\": [ "
                 "{ \"name\": \"Grass\", \"type\": \"Runtime\" }, "
                 "{ \"name\": \"Remote\", \"type\": \"Runtime\" }, "
                 "{ \"name\": \"Plain\", \"type\": \"Runtime\" }, "
                 "{ \"name\": \"Broken\", \"type\": \"Runtime\" } ] }\n") &&
           Write(allocator, graphs.Value().View(), "Graphs.rocksplugin",
                 "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                 "\"friendlyName\": \"Graphs\", \"modules\": [ "
                 "{ \"name\": \"Graph\", \"type\": \"Editor\" } ] }\n") &&
           Write(allocator, grass.Value().View(), "Grass.rocksids.json",
                 "{ \"schema\": 1, \"entries\": [ "
                 "{ \"kind\": \"type\", \"name\": \"rocks::plants::GrassPatch\", \"id\": "
                 "\"10000000000000000000000000000001\", \"aliases\": [], \"retired\": false }, "
                 "{ \"kind\": \"type\", \"name\": \"OldGrass\", \"id\": "
                 "\"10000000000000000000000000000002\", \"aliases\": [], \"retired\": true }, "
                 "{ \"kind\": \"field\", \"name\": \"rocks::plants::GrassPatch::size\", "
                 "\"id\": \"10000000000000000000000000000003\", \"aliases\": [], "
                 "\"retired\": false }, "
                 "{ \"kind\": \"type\", \"name\": \"rocks::Bad\", \"id\": \"bad\" } ] }\n") &&
           Write(allocator, remote.Value().View(), "Remote.rocksids.json",
                 "{ \"schema\": 1, \"entries\": [ "
                 "{ \"kind\": \"type\", \"name\": \"rocks::RemoteTree\", \"id\": "
                 "\"10000000000000000000000000000004\", \"aliases\": [], "
                 "\"retired\": false } ] }\n") &&
           Write(allocator, broken.Value().View(), "Broken.rocksids.json", "{ \"entries\": [") &&
           Write(allocator, graph.Value().View(), "Graph.rocksids.json",
                 "{ \"schema\": 1, \"entries\": [ "
                 "{ \"kind\": \"type\", \"name\": \"rocks::TextureGraph\", \"id\": "
                 "\"20000000000000000000000000000001\", \"aliases\": [], "
                 "\"retired\": false } ] }\n");
}

bool OwnerIs(const Optional<PluginTypeOwner>& owner, StringView plugin, StringView title,
             StringView type, PluginTypeState state) noexcept {
    return owner.HasValue() && owner->plugin == plugin && owner->pluginTitle == title &&
           owner->typeName == type && owner->state == state;
}

} // namespace

TEST(PluginTypeOwners_FindsPluginAndState) {
    SystemAllocator allocator;
    asset_database_test::TempProject root("plugin-type-owners");
    REQUIRE(root.made);
    auto project = TryFormat(allocator, "{}/Project", root.Root());
    REQUIRE(project && WriteProject(allocator, project.Value().View()));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Value().View(), StringView()));
    ProjectPluginSet plugins;
    REQUIRE(ResolveToolPlugins(layout, plugins));
    auto loader = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
    REQUIRE(loader);

    PluginTypeOwners owners(allocator);
    CHECK(!owners.Find(Id(GrassId)).HasValue());
    REQUIRE(owners.Read(plugins, *loader.Value()));
    // 필드와 번호가 틀린 항목, 깨진 파일은 들지 않는다.
    CHECK(owners.Count() == 4);
    CHECK(OwnerIs(owners.Find(Id(GrassId)), "Plants", "Plants and Grass", "Grass Patch",
                  PluginTypeState::Available));
    CHECK(OwnerIs(owners.Find(Id(OldGrassId)), "Plants", "Plants and Grass", "Old Grass",
                  PluginTypeState::Retired));
    CHECK(OwnerIs(owners.Find(Id(RemoteId)), "Plants", "Plants and Grass", "Remote Tree",
                  PluginTypeState::NotInBuild));
    CHECK(OwnerIs(owners.Find(Id(GraphId)), "Graphs", "Graphs", "Texture Graph",
                  PluginTypeState::Disabled));
    CHECK(!owners.Find(Id(GrassFieldId)).HasValue());
    CHECK(!owners.Find(Id(UnknownId)).HasValue());

    // 다시 읽으면 바꾼다(더하지 않는다).
    REQUIRE(owners.Read(plugins, *loader.Value()));
    CHECK(owners.Count() == 4);
}

TEST(PluginTypeOwners_AllocationFailureLeavesNothing) {
    SystemAllocator allocator;
    asset_database_test::TempProject root("plugin-type-owners-memory");
    REQUIRE(root.made);
    auto project = TryFormat(allocator, "{}/Project", root.Root());
    REQUIRE(project && WriteProject(allocator, project.Value().View()));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Value().View(), StringView()));
    ProjectPluginSet plugins;
    REQUIRE(ResolveToolPlugins(layout, plugins));
    auto loader = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
    REQUIRE(loader);

    test::NFailAllocator failing(allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        PluginTypeOwners owners(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> read = owners.Read(plugins, *loader.Value());
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            REQUIRE(read);
            CHECK(owners.Count() == 4);
            break;
        }

        ++failures;
        CHECK(!read && read.Error() == ErrorCode::OutOfMemory);
        CHECK(owners.Count() == 0 && !owners.Find(Id(GrassId)).HasValue());
    }

    CHECK(failures > 0);
}

} // namespace plugin_type_owners_tests_file
