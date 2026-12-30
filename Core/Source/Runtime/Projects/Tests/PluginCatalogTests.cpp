#include "ProjectTestTree.h"

#include <Core/Text/StringBuilder.h>
#include <Projects/PluginCatalog.h>
#include <TestSupport/Test.h>

// 플러그인 카탈로그 시험이다(Docs/Design/RocksStrata 30.4절 5, ST7b2c): 분류 폴더 아래를 찾고, 찾은
// 플러그인 폴더 안은 더 찾지 않으며, bin·obj·out·.git과 없는 뿌리를 건너뛰고, 출처를 싣고, 이름
// 순으로 돌려준다. 이름 겹침(대소문자 무시)과 기술자 오류는 실패이고 내용은 빈다.
using namespace rocks;
using namespace rocks::projects_test;

namespace plugin_catalog_tests_file {

namespace {

// tree 아래 relative 폴더에 name 플러그인 기술자를 쓴다.
bool WritePlugin(const ProjectTestTree& tree, StringView relative, StringView name,
                 StringView text = StringView()) noexcept {
    char folder[192];
    FixedStringBuilder folderText{Span<char>(folder)};
    char file[256];
    FixedStringBuilder fileText{Span<char>(file)};
    char body[256];
    FixedStringBuilder bodyText{Span<char>(body)};
    return folderText.TryAppendFormat("{}/{}", relative, name) &&
           fileText.TryAppendFormat("{}/{}.rocksplugin", folderText.View(), name) &&
           bodyText.TryAppendFormat("{{\"fileVersion\": 1, \"version\": 1, \"versionName\": "
                                    "\"1\", \"friendlyName\": \"{}\"}}",
                                    name) &&
           tree.MakeDirectory(folderText.View()) &&
           tree.Write(fileText.View(), text.IsEmpty() ? bodyText.View() : text);
}

// <root>/<relative> 경로다.
StringView TreePath(const ProjectTestTree& tree, StringView relative, Span<char> out) noexcept {
    FixedStringBuilder text{out};
    (void)text.TryAppendFormat("{}/{}", tree.Root(), relative);
    return text.View();
}

} // namespace

TEST(PluginCatalog_DiscoversPluginFoldersInNameOrder) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(WritePlugin(tree, "Engine/Plugins/Importers", "Zeta"));
    REQUIRE(WritePlugin(tree, "Engine/Plugins/Importers", "Alpha"));
    REQUIRE(WritePlugin(tree, "Engine/Plugins", "Mid"));
    // 찾은 플러그인 폴더 안은 더 찾지 않는다.
    REQUIRE(WritePlugin(tree, "Engine/Plugins/Mid", "Nested"));
    // 건너뛰는 폴더다.
    REQUIRE(WritePlugin(tree, "Engine/Plugins/bin", "Binary"));
    REQUIRE(WritePlugin(tree, "Engine/Plugins/out", "Output"));
    REQUIRE(WritePlugin(tree, "Engine/Plugins/obj", "Object"));
    REQUIRE(WritePlugin(tree, "Engine/Plugins/.git", "Git"));
    REQUIRE(WritePlugin(tree, "Game/Plugins", "Water"));

    // 첫 엔진 뿌리는 끝 구분자가 붙은 경로이고, 둘째는 없는 폴더다(건너뛴다).
    char engine[256];
    char missing[256];
    char project[256];
    const StringView roots[] = {TreePath(tree, "Engine/Plugins/", Span<char>(engine)),
                                TreePath(tree, "Engine/Missing", Span<char>(missing))};
    PluginCatalog catalog;
    REQUIRE(catalog.TryDiscover(Span<const StringView>(roots),
                                TreePath(tree, "Game/Plugins", Span<char>(project))));
    CHECK(catalog.ErrorText().IsEmpty());
    REQUIRE(catalog.Count() == 4);
    CHECK(catalog.At(0).Name() == StringView("Alpha"));
    CHECK(catalog.At(1).Name() == StringView("Mid"));
    CHECK(catalog.At(2).Name() == StringView("Water"));
    CHECK(catalog.At(3).Name() == StringView("Zeta"));
    CHECK(catalog.OriginAt(0) == PluginOrigin::Engine &&
          catalog.OriginAt(2) == PluginOrigin::Project);
    CHECK(catalog.Find("Water") == 2 && catalog.Find("Nested") == IndexNone &&
          catalog.Find("Binary") == IndexNone);

    // 프로젝트 뿌리 없음(빈 값)과 없는 프로젝트 폴더는 엔진 플러그인만이다.
    REQUIRE(catalog.TryDiscover(Span<const StringView>(roots), StringView()));
    CHECK(catalog.Count() == 3);
    char absent[256];
    REQUIRE(catalog.TryDiscover(Span<const StringView>(roots),
                                TreePath(tree, "Absent/Plugins", Span<char>(absent))));
    CHECK(catalog.Count() == 3);
}

// 콘텐츠 마운트와 원본 루트의 이름은 플러그인 이름이 될 수 없다(Docs/Design/AssetSystem 4.8절 2 —
// Content 폴더가 없어도).
TEST(PluginCatalog_ReservedNames) {
    struct Case {
        const char* name;
        const char* reason;
    };
    const Case cases[] = {
        {"Game", "plugin name 'Game' is reserved for the '/Game' content mount."},
        {"Engine", "plugin name 'Engine' is reserved for the '/Engine' content mount."},
        {"gAME", "plugin name 'gAME' is reserved for the '/Game' content mount."},
        {"project", "plugin name 'project' is reserved for the 'Project' asset source root."}};
    for (const Case& entry : cases) {
        ProjectTestTree tree;
        REQUIRE(tree.ready);
        REQUIRE(WritePlugin(tree, "Scene/Plugins", "Water"));
        REQUIRE(WritePlugin(tree, "Scene/Plugins", entry.name));
        char project[256];
        PluginCatalog catalog;
        const Result<void> found = catalog.TryDiscover(
            Span<const StringView>(), TreePath(tree, "Scene/Plugins", Span<char>(project)));
        CHECK(!found && found.Error() == ErrorCode::CorruptData && catalog.Count() == 0);
        CHECK(catalog.ErrorText().Contains(entry.reason, StringComparison::CaseSensitive));
    }

    // 이름의 일부로 들어가는 것은 된다.
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(WritePlugin(tree, "Scene/Plugins", "GameTools"));
    char project[256];
    PluginCatalog catalog;
    CHECK(catalog.TryDiscover(Span<const StringView>(),
                              TreePath(tree, "Scene/Plugins", Span<char>(project))));
    CHECK(catalog.Count() == 1);
}

TEST(PluginCatalog_RejectsDuplicateNamesAndBadDescriptors) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    REQUIRE(WritePlugin(tree, "Engine/Plugins", "Water"));
    REQUIRE(WritePlugin(tree, "Game/Plugins/Fluids", "WATER"));
    char engine[256];
    char project[256];
    const StringView roots[] = {TreePath(tree, "Engine/Plugins", Span<char>(engine))};
    PluginCatalog catalog;
    const Result<void> duplicate = catalog.TryDiscover(
        Span<const StringView>(roots), TreePath(tree, "Game/Plugins", Span<char>(project)));
    CHECK(!duplicate && duplicate.Error() == ErrorCode::CorruptData && catalog.Count() == 0);
    CHECK(catalog.ErrorText().Contains("duplicate plugin 'WATER' (also at ",
                                       StringComparison::CaseSensitive));

    // 기술자 오류는 그 파일 경로로 시작하는 기술자 문장이다(문장 자체는 PluginDescriptor 시험이
    // 본다).
    ProjectTestTree broken;
    REQUIRE(broken.ready);
    REQUIRE(WritePlugin(broken, "Plugins", "Bad", "{\"fileVersion\": 1}"));
    char brokenRoot[256];
    const StringView brokenRoots[] = {TreePath(broken, "Plugins", Span<char>(brokenRoot))};
    const Result<void> read =
        catalog.TryDiscover(Span<const StringView>(brokenRoots), StringView());
    CHECK(!read && read.Error() == ErrorCode::CorruptData && catalog.Count() == 0);
    CHECK(catalog.ErrorText().Contains("Bad.rocksplugin: ", StringComparison::CaseSensitive));
}

} // namespace plugin_catalog_tests_file
