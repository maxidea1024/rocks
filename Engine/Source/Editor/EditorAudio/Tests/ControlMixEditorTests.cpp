#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ControlMixEditorRegistration.h"
#include "EditorControlMixesTestSupport.h"

#include <EditorAudio/ControlMixEditorIds.h>
#include <TestSupport/Test.h>

// 컨트롤 믹스 편집기 시험이다(Docs/Design/AudioSystem 3.60c.4절): 창 내용은 공용 속성 창이고 네
// 명령이 그 믹스에 닿는다. 놓은 뒤에는 명령이 모두 꺼지지만 켠 믹스는 남는다.
namespace control_mix_editor_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;

TEST(EditorAudio_ControlMixEditorCommands) {
    MixScene scene("MixEditor", "MixEditorEngine");
    REQUIRE(scene.made && scene.Register());
    editor::ControlMixEditorRegistration registration(scene.allocator);
    const editor::ControlMixEditorRegistration::Shell shell{.extensions = scene.preview.extensions,
                                                            .commands = scene.commands,
                                                            .menus = scene.menus,
                                                            .mixes = scene.mixes};
    REQUIRE(registration.Register(shell, {}));
    CHECK(registration.Register(shell, {}).Error() == ErrorCode::AlreadyExists);
    const TypeId type = ObjectTypeIdOf<ControlMix>();
    CHECK(scene.preview.extensions.AssetEditorName(type) == editor::ControlMixEditorName);

    const AssetId mix = FixedId(MixId);
    auto content = scene.MakeContent(mix, type);
    REQUIRE(content && content.Value().element && content.Value().commands);
    CHECK(content.Value().docks == nullptr && scene.detailsMade == 1);
    const SharedPtr<ui::CommandList> commands = content.Value().commands;
    CHECK(commands->IsEnabled(editor::ControlMixEditorActivateCommand));
    CHECK(commands->IsEnabled(editor::ControlMixEditorSoloCommand));
    CHECK(commands->IsEnabled(editor::ControlMixEditorDeactivateAllCommand));
    CHECK(!commands->IsEnabled(editor::ControlMixEditorDeactivateCommand));

    CHECK(commands->Execute(editor::ControlMixEditorActivateCommand) && scene.mixes.IsActive(mix));
    CHECK(commands->Execute(editor::ControlMixEditorDeactivateCommand) &&
          !scene.mixes.IsActive(mix));
    CHECK(commands->Execute(editor::ControlMixEditorSoloCommand) && scene.mixes.IsActive(mix));
    CHECK(commands->Execute(editor::ControlMixEditorDeactivateAllCommand) &&
          !scene.mixes.IsActive(mix));
    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(type, *content.Value().element, {}));

    REQUIRE(commands->Execute(editor::ControlMixEditorActivateCommand));
    content.Value().release.Execute();
    CHECK(scene.detailsReleased == 1);
    CHECK(!commands->IsEnabled(editor::ControlMixEditorActivateCommand) &&
          !commands->IsEnabled(editor::ControlMixEditorDeactivateCommand) &&
          !commands->IsEnabled(editor::ControlMixEditorDeactivateAllCommand) &&
          !commands->IsEnabled(editor::ControlMixEditorSoloCommand));
    CHECK(scene.mixes.IsActive(mix));

    registration.Release();
    CHECK(scene.preview.extensions.AssetEditorName(type).IsEmpty());
    REQUIRE(registration.Register(shell, {}));
}

} // namespace control_mix_editor_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
