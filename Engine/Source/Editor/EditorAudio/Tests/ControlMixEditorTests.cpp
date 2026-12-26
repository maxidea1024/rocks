#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/EngineAudio/Tests/ControlMixProfileTestSupport.h"
#include "../Private/ControlMixEditorRegistration.h"
#include "EditorControlMixesTestSupport.h"

#include <EditorAudio/ControlMixEditorIds.h>
#include <EngineAudio/ControlMixProfiles.h>
#include <Input/InputEvent.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/SpinBox.h>

// 컨트롤 믹스 편집기 시험이다(Docs/Design/AudioSystem 3.60c.4절): 창 내용은 프로필 번호 칸과 공용
// 속성 창이고 명령이 그 믹스에 닿는다. 놓은 뒤에는 명령이 모두 꺼지지만 켠 믹스는 남는다. 프로필은
// 3.65.3절이다.
namespace control_mix_editor_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;
using control_mix_profile_test::ProfileConfig;

namespace {

editor::ControlMixEditorRegistration::Shell ShellOf(MixScene& scene) noexcept {
    return {.extensions = scene.preview.extensions,
            .commands = scene.commands,
            .menus = scene.menus,
            .notifications = scene.preview.notifications,
            .mixes = scene.mixes};
}

ui::SpinBox* FindProfileBox(ui::Element& element) noexcept {
    if (auto* box = ui::ElementCast<ui::SpinBox>(&element)) {
        return box;
    }

    for (usize at = 0; at < element.ChildCount(); ++at) {
        if (ui::SpinBox* found = FindProfileBox(*element.ChildAt(at))) {
            return found;
        }
    }

    return nullptr;
}

// 믹스 에셋 첫 단계의 목표다(단계가 없으면 -1).
float StageValueOf(MixScene& scene) noexcept {
    auto borrowed = scene.Packages().Registry().Resolve<ControlMix>(
        scene.Packages().Access(), RepresentativeOf(scene.Packages(), MixId));
    return borrowed && borrowed.Value().Get() && !borrowed.Value().Get().Value()->stages.IsEmpty()
               ? borrowed.Value().Get().Value()->stages[0].value
               : -1.0f;
}

} // namespace

TEST(EditorAudio_ControlMixEditorCommands) {
    MixScene scene("MixEditor", "MixEditorEngine");
    REQUIRE(scene.made && scene.Register());
    editor::ControlMixEditorRegistration registration(scene.allocator);
    const editor::ControlMixEditorRegistration::Shell shell = ShellOf(scene);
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
          !commands->IsEnabled(editor::ControlMixEditorSoloCommand) &&
          !commands->IsEnabled(editor::ControlMixEditorSaveProfileCommand) &&
          !commands->IsEnabled(editor::ControlMixEditorLoadProfileCommand));
    CHECK(scene.mixes.IsActive(mix));

    registration.Release();
    CHECK(scene.preview.extensions.AssetEditorName(type).IsEmpty());
    REQUIRE(registration.Register(shell, {}));
}

// 저장한 프로필을 불러오면 단계가 되돌리기 한 번으로 바뀌고 믹스가 켜진다. 번호 칸이 프로필을
// 고르고, 없는 버스의 단계는 빠진다.
TEST(EditorAudio_ControlMixEditorProfiles) {
    ProfileConfig settings;
    MixScene scene("MixProfiles", "MixProfilesEngine");
    REQUIRE(scene.made && scene.Register());
    editor::ControlMixEditorRegistration registration(scene.allocator);
    REQUIRE(registration.Register(ShellOf(scene), {}));
    const AssetId mix = FixedId(MixId);
    auto content = scene.MakeContent(mix, ObjectTypeIdOf<ControlMix>());
    REQUIRE(content && scene.Show(content.Value()));
    const SharedPtr<ui::CommandList> commands = content.Value().commands;
    const auto run = [&](Guid command) noexcept { return commands->Execute(command); };

    // 설정 문맥이 없으면 저장도 불러오기도 할 수 없다.
    REQUIRE(run(editor::ControlMixEditorSaveProfileCommand));
    CHECK(scene.NoticeIs(0, "Mix could not be saved to profile 0",
                         "There is no user settings folder"));
    REQUIRE(run(editor::ControlMixEditorLoadProfileCommand));
    CHECK(scene.NoticeIs(1, "Mix could not be loaded from profile 0",
                         "There is no user settings folder"));
    scene.preview.extensions.AttachEngineContext({.settings = settings.context.Get()});
    REQUIRE(run(editor::ControlMixEditorLoadProfileCommand));
    CHECK(scene.NoticeIs(2, "Mix could not be loaded from profile 0",
                         "This profile has not been saved"));
    CHECK(!scene.mixes.IsActive(mix));

    // 저장하지 않은 편집도 프로필에 든다.
    REQUIRE(scene.SetStageValue(0.25f));
    REQUIRE(run(editor::ControlMixEditorSaveProfileCommand));
    CHECK(scene.NoticeIs(3, "Mix was saved to profile 0", ""));
    CHECK(settings.OnlyValue(mix, 0) == 0.25f);
    CHECK(settings.Find(mix, 0)->stages[0].bus == FixedId(BusId));

    REQUIRE(scene.SetStageValue(0.75f));
    REQUIRE(run(editor::ControlMixEditorLoadProfileCommand));
    CHECK(scene.NoticeIs(4, "Mix was loaded from profile 0", ""));
    CHECK(StageValueOf(scene) == 0.25f && scene.mixes.IsActive(mix));
    scene.Frames(FadeFrames);
    CHECK(MixScene::BusIs(scene.Preview(), 0.25f));
    REQUIRE(scene.Undo(MixId));
    CHECK(StageValueOf(scene) == 0.75f);

    // 번호 칸으로 다른 프로필을 고른다.
    ui::SpinBox* box = FindProfileBox(*content.Value().element);
    REQUIRE(box != nullptr);
    REQUIRE(scene.app.SetFocus(0, *box, ui::FocusCause::Pointer));
    REQUIRE(scene.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)));
    CHECK(box->Value() == 1.0);
    REQUIRE(run(editor::ControlMixEditorSaveProfileCommand));
    CHECK(settings.OnlyValue(mix, 1) == 0.75f && settings.OnlyValue(mix, 0) == 0.25f);

    // 없는 버스의 단계는 빼고 알린다. 잘못된 값은 에셋을 고치지 않는다.
    ControlMixProfileStage stages[] = {{.bus = FixedId(BusId), .value = 0.5f},
                                       {.bus = FixedId(MixId + 1000), .value = 0.5f}};
    const Span<const ControlMixProfileStage> both(stages, 2);
    REQUIRE(settings.Store(mix, 1, both));
    REQUIRE(run(editor::ControlMixEditorLoadProfileCommand));
    CHECK(StageValueOf(scene) == 0.5f);
    CHECK(scene.NoticeIs(6, "Mix was loaded from profile 1",
                         "1 stage was skipped because the control bus does not exist"));
    stages[1] = stages[0];
    stages[0].value = 0.125f;
    REQUIRE(settings.Store(mix, 1, both));
    REQUIRE(run(editor::ControlMixEditorLoadProfileCommand));
    CHECK(StageValueOf(scene) == 0.5f);
    CHECK(scene.NoticeIs(7, "Mix could not be loaded from profile 1", "InvalidArgument"));

    content.Value().release.Execute();
    registration.Release();
    scene.preview.extensions.AttachEngineContext({});
}

} // namespace control_mix_editor_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
