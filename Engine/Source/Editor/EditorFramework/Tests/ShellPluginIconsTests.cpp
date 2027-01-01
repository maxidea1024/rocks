#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/Shell/ShellPluginIcons.h"

#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ToolPlugins.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Projects/ProjectPluginSet.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiRender/VectorImageAtlas.h>

// 플러그인 아이콘 시험이다(Docs/Design/Foliage 11.11절): 켜진 플러그인의 아이콘만 등록하고, 폴더가
// 없거나 깨진 플러그인이 있어도 나머지는 등록한다.
namespace shell_plugin_icons_tests_file {

using namespace rocks;

namespace {

constexpr StringView GoodIcon =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<path fill=\"#fff\" d=\"M2 2h12v12H2z\"/></svg>";

bool WriteIn(Allocator& allocator, StringView folder, StringView name, StringView text) noexcept {
    auto path = TryFormat(allocator, "{}/{}", folder, name);
    platform::File file;
    return path &&
           platform::MakeDirectoryTree(platform::PhysicalFileSystem(), folder.Data(),
                                       folder.ByteCount()) &&
           file.Open(platform::PhysicalFileSystem(), path.Value().View().Data(),
                     path.Value().View().ByteCount(), platform::FileOpenMode::CreateAlways) &&
           file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
}

bool WritePluginAt(Allocator& allocator, StringView project, StringView name) noexcept {
    auto folder = TryFormat(allocator, "{}/Plugins/{}", project, name);
    auto descriptor = TryFormat(allocator, "{}.rocksplugin", name);
    auto text = TryFormat(allocator,
                          "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                          "\"friendlyName\": \"{}\" }}\n",
                          name);
    return folder && descriptor && text &&
           WriteIn(allocator, folder.Value().View(), descriptor.Value().View(),
                   text.Value().View());
}

bool WriteIcon(Allocator& allocator, StringView project, StringView plugin,
               StringView text) noexcept {
    auto folder =
        TryFormat(allocator, "{}/Plugins/{}/Content/Editor/Icons/{}", project, plugin, plugin);
    return folder && WriteIn(allocator, folder.Value().View(), "Mode.svg", text);
}

bool HasIcon(const ui::VectorImageAtlas& icons, StringView path) noexcept {
    for (usize index = 0; index < icons.ImageCount(); ++index) {
        if (icons.ImagePath(index) == path) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(ShellPluginIcons_RegistersEnabledPlugins) {
    SystemAllocator allocator;
    asset_database_test::TempProject root("shell-plugin-icons");
    REQUIRE(root.made);
    auto project = TryFormat(allocator, "{}/Project", root.Root());
    REQUIRE(project);
    const StringView folder = project.Value().View();
    // Broken은 이름으로 Grass보다 앞이고 Moss는 꺼져 있고 Plain은 아이콘이 없다.
    REQUIRE(WriteIn(allocator, folder, "Forest.rocksproject",
                    "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ "
                    "{ \"name\": \"Broken\", \"enabled\": true }, "
                    "{ \"name\": \"Grass\", \"enabled\": true }, "
                    "{ \"name\": \"Moss\", \"enabled\": false }, "
                    "{ \"name\": \"Plain\", \"enabled\": true } ] }\n") &&
            WritePluginAt(allocator, folder, "Broken") &&
            WritePluginAt(allocator, folder, "Grass") && WritePluginAt(allocator, folder, "Moss") &&
            WritePluginAt(allocator, folder, "Plain") &&
            WriteIcon(allocator, folder, "Broken", "not an image") &&
            WriteIcon(allocator, folder, "Grass", GoodIcon) &&
            WriteIcon(allocator, folder, "Moss", GoodIcon));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(folder, StringView()));
    ProjectPluginSet plugins;
    REQUIRE(ResolveToolPlugins(layout, plugins) && plugins.Count() == 3);

    ui::NullUiRenderer renderer(allocator);
    ui::VectorImageAtlas icons(allocator, renderer);
    CHECK(editor::RegisterPluginIcons(icons, platform::PhysicalFileSystem(), plugins) == 1);
    CHECK(HasIcon(icons, "Grass/Mode"));
    CHECK(!HasIcon(icons, "Moss/Mode"));
    CHECK(!HasIcon(icons, "Broken/Mode"));
}

} // namespace shell_plugin_icons_tests_file
