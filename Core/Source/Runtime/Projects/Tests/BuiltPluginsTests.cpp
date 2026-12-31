#include "ProjectTestTree.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Projects/BuiltPlugins.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 켜진 플러그인 고르기 시험이다(Docs/Design/ShaderSystem 16.9절 SSD117·SSD118): 모듈 이름으로 고른
// 플러그인과 이름으로 고른 플러그인이, 기대는 플러그인을 몇 단계든 함께 데려온다.
using namespace rocks;
using namespace rocks::projects_test;

namespace built_plugins_tests_file {

namespace {

// 이름 순으로 놓이는 시험 플러그인이다. 결과의 번호가 이 순서다.
//   Alone   모듈 AloneRuntime
//   Base    모듈 없음(셰이더만 있는 플러그인)
//   Left    모듈 LeftEditor, Right에 기댐
//   Middle  모듈 MiddleRuntime, Base에 기댐
//   Right   모듈 RightEditor, Left에 기댐
//   Top     모듈 TopRuntime·TopEditor, Middle에 기댐
struct PluginText {
    const char* name;
    const char* modules;
    const char* dependencies;
};

constexpr PluginText Plugins[] = {
    {"Alone", "{\"name\": \"AloneRuntime\", \"type\": \"Runtime\"}", ""},
    {"Base", "", ""},
    {"Left", "{\"name\": \"LeftEditor\", \"type\": \"Editor\"}",
     "{\"name\": \"Right\", \"enabled\": true}"},
    {"Middle", "{\"name\": \"MiddleRuntime\", \"type\": \"Runtime\"}",
     "{\"name\": \"Base\", \"enabled\": true}"},
    {"Right", "{\"name\": \"RightEditor\", \"type\": \"Editor\"}",
     "{\"name\": \"Left\", \"enabled\": true}"},
    {"Top",
     "{\"name\": \"TopRuntime\", \"type\": \"Runtime\"}, {\"name\": \"TopEditor\", \"type\": "
     "\"Editor\"}",
     "{\"name\": \"Middle\", \"enabled\": true}"}};

constexpr usize Alone = 0;
constexpr usize Base = 1;
constexpr usize Left = 2;
constexpr usize Middle = 3;
constexpr usize Right = 4;
constexpr usize Top = 5;

bool WritePlugin(const ProjectTestTree& tree, const PluginText& plugin) noexcept {
    char folder[96];
    FixedStringBuilder folderText{Span<char>(folder)};
    char file[160];
    FixedStringBuilder fileText{Span<char>(file)};
    char body[512];
    FixedStringBuilder bodyText{Span<char>(body)};
    return folderText.TryAppendFormat("Plugins/{}", StringView(plugin.name)) &&
           fileText.TryAppendFormat("{}/{}.rocksplugin", folderText.View(),
                                    StringView(plugin.name)) &&
           bodyText.TryAppendFormat(
               "{{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": "
               "\"{}\", \"modules\": [{}], \"plugins\": [{}]}}",
               StringView(plugin.name), StringView(plugin.modules),
               StringView(plugin.dependencies)) &&
           tree.MakeDirectory(folderText.View()) && tree.Write(fileText.View(), bodyText.View());
}

struct CatalogBench {
    CatalogBench() noexcept {
        ready = tree.ready;
        for (const PluginText& plugin : Plugins) {
            ready = ready && WritePlugin(tree, plugin);
        }

        ready = ready && Discover() && catalog.Count() == ArraySize;
    }

    bool Discover() noexcept {
        char path[256];
        FixedStringBuilder text{Span<char>(path)};
        if (!text.TryAppendFormat("{}/Plugins", tree.Root())) {
            return false;
        }

        const StringView roots[] = {text.View()};
        return catalog.TryDiscover(roots, StringView()).IsOk();
    }

    static constexpr usize ArraySize = sizeof(Plugins) / sizeof(Plugins[0]);
    ProjectTestTree tree;
    PluginCatalog catalog;
    bool ready = false;
};

bool Same(const Array<usize>& plugins, Span<const usize> expected) noexcept {
    bool same = plugins.Size() == expected.Size();
    for (usize index = 0; same && index < expected.Size(); ++index) {
        same = plugins[index] == expected[index];
    }

    return same;
}

} // namespace

TEST(BuiltPlugins_FindsPluginsOfBuiltModules) {
    CatalogBench bench;
    REQUIRE(bench.ready);
    SystemAllocator allocator;
    Array<usize> plugins(allocator);
    // 앞의 내용은 지운다.
    REQUIRE(plugins.TryPushBack(100));

    // 모듈이 없는 표와, 플러그인의 모듈이 없는 표다.
    REQUIRE(FindBuiltPlugins(bench.catalog, {}, plugins));
    CHECK(plugins.IsEmpty());
    const StringView engine[] = {"Core", "Renderer", "Top", "toprUNTIME", "TopRuntimeExtra"};
    REQUIRE(FindBuiltPlugins(bench.catalog, engine, plugins));
    CHECK(plugins.IsEmpty());

    // 기대는 플러그인이 없는 것이다.
    const StringView alone[] = {"Core", "AloneRuntime"};
    const usize onlyAlone[] = {Alone};
    REQUIRE(FindBuiltPlugins(bench.catalog, alone, plugins));
    CHECK(Same(plugins, onlyAlone));

    // 모듈 하나만 들어도 켜진 것이고, 두 단계 아래의 모듈 없는 플러그인까지 온다.
    const StringView top[] = {"TopEditor"};
    const usize chain[] = {Base, Middle, Top};
    REQUIRE(FindBuiltPlugins(bench.catalog, top, plugins));
    CHECK(Same(plugins, chain));

    // 서로 기대는 둘은 어느 쪽에서 들어와도 한 번씩이다.
    const StringView left[] = {"LeftEditor"};
    const usize both[] = {Left, Right};
    REQUIRE(FindBuiltPlugins(bench.catalog, left, plugins));
    CHECK(Same(plugins, both));

    // 모듈의 순서와 되풀이는 결과를 바꾸지 않는다.
    const StringView all[] = {"TopRuntime", "RightEditor",  "TopEditor", "MiddleRuntime",
                              "LeftEditor", "AloneRuntime", "TopRuntime"};
    const usize every[] = {Alone, Base, Left, Middle, Right, Top};
    REQUIRE(FindBuiltPlugins(bench.catalog, all, plugins));
    CHECK(Same(plugins, every));

    const PluginCatalog empty;
    REQUIRE(FindBuiltPlugins(empty, all, plugins));
    CHECK(plugins.IsEmpty());
}

TEST(BuiltPlugins_FindsOnePluginByName) {
    CatalogBench bench;
    REQUIRE(bench.ready);
    SystemAllocator allocator;
    Array<usize> plugins(allocator);
    const usize chain[] = {Base, Middle, Top};
    REQUIRE(FindPluginWithDependencies(bench.catalog, "Top", plugins));
    CHECK(Same(plugins, chain));
    const usize base[] = {Base};
    REQUIRE(FindPluginWithDependencies(bench.catalog, "Base", plugins));
    CHECK(Same(plugins, base));
    const usize both[] = {Left, Right};
    REQUIRE(FindPluginWithDependencies(bench.catalog, "Right", plugins));
    CHECK(Same(plugins, both));

    // 이름은 대소문자를 가린다. 실패하면 앞의 결과가 남지 않는다.
    const StringView names[] = {"", "top", "TopRuntime"};
    for (const StringView missing : names) {
        const auto found = FindPluginWithDependencies(bench.catalog, missing, plugins);
        CHECK(!found && found.Error() == ErrorCode::NotFound && plugins.IsEmpty());
    }

    const PluginCatalog empty;
    CHECK(FindPluginWithDependencies(empty, "Top", plugins).Error() == ErrorCode::NotFound);
}

// 기대는 플러그인이 폴더에 없으면 조용히 빼지 않는다. 고르지 않은 플러그인의 것은 상관없다.
TEST(BuiltPlugins_ReportsMissingDependencies) {
    CatalogBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        WritePlugin(bench.tree, {"Broken", "{\"name\": \"BrokenRuntime\", \"type\": \"Runtime\"}",
                                 "{\"name\": \"Lost\", \"enabled\": true}"}));
    REQUIRE(bench.Discover());
    SystemAllocator allocator;
    Array<usize> plugins(allocator);
    const StringView broken[] = {"AloneRuntime", "BrokenRuntime"};
    const auto found = FindBuiltPlugins(bench.catalog, broken, plugins);
    CHECK(!found && found.Error() == ErrorCode::NotFound && plugins.IsEmpty());
    CHECK(FindPluginWithDependencies(bench.catalog, "Broken", plugins).Error() ==
          ErrorCode::NotFound);
    CHECK(plugins.IsEmpty());
    const StringView alone[] = {"AloneRuntime"};
    REQUIRE(FindBuiltPlugins(bench.catalog, alone, plugins));
    CHECK(plugins.Size() == 1);
}

// 결과를 담는 할당이 실패하면 그 오류이고 결과는 비어 있다.
TEST(BuiltPlugins_ReportsAllocationFailures) {
    CatalogBench bench;
    REQUIRE(bench.ready);
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    const StringView all[] = {"TopRuntime", "LeftEditor", "AloneRuntime"};
    bool failedOnce = false;
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(attempt < 32);
        Array<usize> plugins(failing);
        failing.FailOnAttempt(attempt);
        const auto found = FindBuiltPlugins(bench.catalog, all, plugins);
        if (found) {
            failing.DisableFailure();
            CHECK(plugins.Size() == bench.catalog.Count());
            break;
        }

        failedOnce = true;
        CHECK(found.Error() == ErrorCode::OutOfMemory && plugins.IsEmpty());
    }

    CHECK(failedOnce);
}

} // namespace built_plugins_tests_file
