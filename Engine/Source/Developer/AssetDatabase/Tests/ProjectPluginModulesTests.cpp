#include "AssetDatabaseTestSupport.h"

#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ProjectPluginModules.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringBuilder.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>

// 프로젝트가 켠 플러그인 모듈 모으기 시험이다(Docs/Design/BuildTargets 3.10절 2항·3.13절): 범위마다
// 모으는 형식, 이 실행 파일에 없는 모듈의 갈래.
using namespace rocks;
namespace project_plugin_modules_tests_file {

namespace {

constexpr usize RowCount = 3;
constexpr const char* RowNames[RowCount] = {"PlantRuntime", "PlantTools", "PlantEditor"};

template <usize Index>
const ModuleEntry& Entry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>(RowNames[Index]);
    return entry;
}

constexpr ModuleTableRow Rows[RowCount] = {
    {"PlantRuntime", &Entry<0>, nullptr, 0, LoadingPhase::Default, false},
    {"PlantTools", &Entry<1>, nullptr, 0, LoadingPhase::Default, false},
    {"PlantEditor", &Entry<2>, nullptr, 0, LoadingPhase::PostEngineInit, false},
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

bool NamesAre(Span<const StringView> actual, Span<const StringView> expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(ProjectPluginModules_ScopeDecidesDeveloperModules) {
    SystemAllocator allocator;
    asset_database_test::TempProject root("plugin-modules");
    REQUIRE(root.made);
    auto project = TryFormat(allocator, "{}/Project", root.Root());
    auto plugin = TryFormat(allocator, "{}/Project/Plugins/Plant", root.Root());
    REQUIRE(project && plugin);
    REQUIRE(Write(allocator, project.Value().View(), "Scene.rocksproject",
                  "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { \"name\": "
                  "\"Plant\", \"enabled\": true } ] }\n"));
    // 도구가 스스로 시작하지 않는 모듈(None)과 Editor 모듈은 어느 범위에서도 모으지 않는다.
    REQUIRE(Write(allocator, plugin.Value().View(), "Plant.rocksplugin",
                  "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                  "\"friendlyName\": \"Plant\", \"modules\": [ "
                  "{ \"name\": \"PlantRuntime\", \"type\": \"Runtime\" }, "
                  "{ \"name\": \"PlantMissing\", \"type\": \"Runtime\" }, "
                  "{ \"name\": \"PlantTools\", \"type\": \"Developer\" }, "
                  "{ \"name\": \"PlantMissingTools\", \"type\": \"Developer\" }, "
                  "{ \"name\": \"PlantManual\", \"type\": \"Developer\", \"loadingPhase\": "
                  "\"None\" }, "
                  "{ \"name\": \"PlantEditor\", \"type\": \"Editor\" } ] }\n"));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Value().View(), StringView()));
    auto loader = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
    REQUIRE(loader);

    ProjectPluginModules plugins(allocator);
    const StringView runtime[] = {"PlantRuntime"};
    const StringView both[] = {"PlantRuntime", "PlantTools"};
    const StringView missing[] = {"PlantMissing"};
    const StringView missingTools[] = {"PlantMissingTools"};
    REQUIRE(plugins.Collect(layout, *loader.Value(), PluginModuleScope::RuntimeAndDeveloper));
    CHECK(NamesAre(plugins.Linked(), both) && NamesAre(plugins.NotLinked(), missing) &&
          NamesAre(plugins.NotLinkedTools(), missingTools));
    REQUIRE(plugins.Collect(layout, *loader.Value()));
    CHECK(NamesAre(plugins.Linked(), runtime) && NamesAre(plugins.NotLinked(), missing) &&
          plugins.NotLinkedTools().IsEmpty());
}

} // namespace project_plugin_modules_tests_file
