#include <Launch/Private/ArgumentMatch.h>
#include <Launch/Private/PluginExclusion.h>

#include "../../Projects/Tests/ProjectTestTree.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Projects/PluginDescriptor.h>
#include <TestSupport/Test.h>

// 켜지 않은 엔진 플러그인을 로더 테이블에서 빼는 순서 시험이다(Docs/Design/BuildTargets 3.13절).
namespace plugin_exclusion_tests_file {

using namespace rocks;

namespace {

constexpr usize RowCount = 5;
constexpr const char* RowNames[RowCount] = {"Kept", "Meshes", "MeshTools", "Water", "Game"};

template <usize Index>
const ModuleEntry& Entry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>(RowNames[Index]);
    return entry;
}

constexpr const char* MeshesOnly[] = {"Meshes"};
constexpr const char* WaterOnly[] = {"Water"};

// 플러그인 MeshTools가 플러그인 Meshes에, 남는 모듈 Game이 플러그인 Water에 기댄다.
constexpr ModuleTableRow Rows[RowCount] = {
    {"Kept", &Entry<0>, nullptr, 0, LoadingPhase::Default, false},
    {"Meshes", &Entry<1>, nullptr, 0, LoadingPhase::Default, false},
    {"MeshTools", &Entry<2>, MeshesOnly, 1, LoadingPhase::Default, false},
    {"Water", &Entry<3>, nullptr, 0, LoadingPhase::Default, false},
    {"Game", &Entry<4>, WaterOnly, 1, LoadingPhase::Default, false},
};

// tree의 name 폴더에 모듈 하나짜리 플러그인 name을 쓰고 읽는다(플러그인 이름은 폴더 이름과 같아야
// 한다).
bool ReadPlugin(const projects_test::ProjectTestTree& tree, StringView name,
                PluginDescriptor& out) noexcept {
    char text[512];
    FixedStringBuilder body{Span<char>(text)};
    char file[256];
    FixedStringBuilder relative{Span<char>(file)};
    char full[256];
    FixedStringBuilder path{Span<char>(full)};
    return body.TryAppendFormat(
               "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
               "\"friendlyName\": \"{}\", \"modules\": [ {{ \"name\": \"{}\", \"type\": "
               "\"Runtime\" }} ] }}",
               name, name) &&
           relative.TryAppendFormat("{}/{}.rocksplugin", name, name) && tree.MakeDirectory(name) &&
           tree.Write(relative.View(), body.View()) &&
           path.TryAppendFormat("{}/{}", tree.Root(), relative.View()) &&
           out.TryRead(path.View()).IsOk();
}

} // namespace

// 목록 순서와 상관없이 서로 기대는 플러그인이 모두 빠지고, 남는 모듈이 기대는 플러그인 하나 때문에
// 나머지가 남지 않는다.
TEST(PluginExclusion_ExcludesEachPluginOnItsOwn) {
    SystemAllocator allocator;
    projects_test::ProjectTestTree tree;
    REQUIRE(tree.ready);
    PluginDescriptor meshes;
    PluginDescriptor meshTools;
    PluginDescriptor water;
    REQUIRE(ReadPlugin(tree, "Meshes", meshes) && ReadPlugin(tree, "MeshTools", meshTools) &&
            ReadPlugin(tree, "Water", water));
    const PluginDescriptor* const forward[] = {&water, &meshes, &meshTools};
    const PluginDescriptor* const backward[] = {&meshTools, &meshes, &water};
    for (const Span<const PluginDescriptor* const> plugins :
         {Span<const PluginDescriptor* const>(forward),
          Span<const PluginDescriptor* const>(backward)}) {
        auto loader = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
        REQUIRE(loader);
        ModuleLoader& modules = *loader.Value();
        CHECK(launch::detail::ExcludePluginModules(modules, plugins, "Scene", allocator) == 2);
        CHECK(!modules.State("Meshes").HasValue() && !modules.State("MeshTools").HasValue());
        CHECK(modules.State("Water").HasValue() && modules.ModuleCount() == 3);
        CHECK(modules.Load("Game").IsOk() && modules.IsStarted("Water"));
        // 이미 시작한 로더에서는 아무것도 빼지 않는다.
        CHECK(launch::detail::ExcludePluginModules(modules, plugins, "Scene", allocator) == 0);
        CHECK(modules.ModuleCount() == 3);
    }

    auto loader = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
    REQUIRE(loader);
    CHECK(launch::detail::ExcludePluginModules(*loader.Value(), {}, "Scene", allocator) == 0);
}

TEST(PluginExclusion_MatchesArguments) {
    const StringView arguments[] = {"D:/Game", "--run=text-sync"};
    const StringView exact[] = {"--run=text-sync"};
    const StringView prefix[] = {"--run="};
    const StringView shorter[] = {"--run=text"};
    const StringView other[] = {"--RUN=text-sync", "--self-test"};
    CHECK(launch::detail::HasAnyArgument(arguments, exact));
    CHECK(launch::detail::HasAnyArgument(arguments, prefix));
    CHECK(!launch::detail::HasAnyArgument(arguments, shorter));
    CHECK(!launch::detail::HasAnyArgument(arguments, other));
    CHECK(!launch::detail::HasAnyArgument(arguments, {}));
    CHECK(!launch::detail::HasAnyArgument({}, exact));
}

} // namespace plugin_exclusion_tests_file
