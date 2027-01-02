#include "../../../Developer/AssetDatabase/Tests/PluginTypeTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/AssetEditorMissing.h"

#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>

// 에셋을 열 편집기가 없는 까닭의 시험이다(Docs/Design/TextureGraph 10.6절): 플러그인의 상태 넷,
// 편집을 받지 않는 종류, 어느 플러그인의 것도 아닌 타입.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_editor_missing_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using editor::AssetEditorMissingText;
using editor::AssetKindRegistry;
using plugin_type_test::PluginTypeScene;

namespace {

constexpr StringView MeadowPath = "/Game/Props/Meadow";
constexpr TypeId MeadowType{77, 901};

bool Reads(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto resolved = ResolveText(text, source.Acquire());
    return resolved && resolved.Value().value.View() == expected;
}

} // namespace

TEST(AssetEditorMissing_NamesPluginState) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "editor-missing", "editor-missing-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    AssetKindRegistry kinds(env.allocator);
    const struct {
        PluginTypeState state;
        StringView text;
    } cases[] = {
        {PluginTypeState::Disabled,
         "Meadow needs the Stones and Moss plugin, which this project turns off. Turn it on in "
         "Quarry.rocksproject and restart the editor."},
        {PluginTypeState::NotInBuild,
         "Meadow needs the Stones and Moss plugin, which is not part of this editor build."},
        {PluginTypeState::Retired,
         "Meadow uses Old Stone, which the Stones and Moss plugin no longer has."},
        {PluginTypeState::Available,
         "Meadow needs Old Stone from the Stones and Moss plugin, which did not start. See the "
         "log."},
    };
    for (const auto& row : cases) {
        PluginTypeScene stones(env.allocator, "editor-missing-plugin", MeadowType, row.state);
        REQUIRE(stones.ready);
        scene.session.SetPlugins(stones.plugins, *stones.loader);
        CHECK(
            Reads(AssetEditorMissingText(scene.session, &kinds, MeadowType, MeadowPath), row.text));
    }
}

TEST(AssetEditorMissing_KindsAndUnknownTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "editor-missing-kind", "editor-missing-kind-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    AssetKindRegistry kinds(env.allocator);
    constexpr StringView Unknown = "No editor is available for Meadow.";
    CHECK(Reads(AssetEditorMissingText(scene.session, &kinds, MeadowType, MeadowPath), Unknown));
    CHECK(Reads(AssetEditorMissingText(scene.session, nullptr, MeadowType, MeadowPath), Unknown));

    // 여는 함수가 없는 종류다.
    auto kind = kinds.Register({.type = MeadowType, .displayName = Text::FromValue("Meadow Set")});
    REQUIRE(kind);
    REQUIRE(!kinds.CanOpen(MeadowType));
    CHECK(Reads(AssetEditorMissingText(scene.session, &kinds, MeadowType, MeadowPath),
                "A Meadow Set does not support being edited!"));

    // 알림을 받을 곳이 없어도 로그로 끝난다.
    editor::NotifyAssetEditorMissing(env.allocator, nullptr, Text::FromValue(Unknown), MeadowPath);
}

} // namespace asset_editor_missing_tests_file

#endif
