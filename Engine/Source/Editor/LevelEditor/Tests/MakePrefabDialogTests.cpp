#include "../Private/Prefab/MakePrefabDialog.h"
#include "LevelScriptTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/TextComboBox.h>

// prefab의 기준점을 묻는 창의 시험이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md): 기준 Actor와
// OK 단추의 켜짐, 답 한 번, 취소와 놓기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace make_prefab_dialog_tests_file {

using namespace level_script_test;
using editor::MakePrefabDialog;
using editor::MakePrefabOptions;
using editor::PrefabPivotKind;

namespace {

constexpr usize OkButton = 0;
constexpr usize CancelButton = 1;

struct DialogBench {
    explicit DialogBench(AssetEnv& env) noexcept : bench(env) {
        auto made = UniquePtr<MakePrefabDialog>::TryMake(env.allocator, env.allocator);
        REQUIRE(made);
        dialog = Move(made.Value());
    }

    Result<void> Show(const MakePrefabOptions& options) noexcept {
        return dialog->Show({.from = *bench.window.root,
                             .source = *bench.scene.levels,
                             .shaper = bench.window.shaper,
                             .options = options,
                             .reply = MakePrefabDialog::Reply::CreateLambda(
                                 [this](bool ok, const MakePrefabOptions& chosen) noexcept {
                                     ++replies;
                                     confirmed = ok;
                                     answer = chosen;
                                 })});
    }

    bool CanConfirm() noexcept {
        return dialog->Dialog()->ButtonAt(OkButton)->IsEnabled();
    }

    LevelScriptBench bench;
    UniquePtr<MakePrefabDialog> dialog;
    MakePrefabOptions answer;
    uint32 replies = 0;
    bool confirmed = false;
};

} // namespace

// 종류가 Actor일 때만 기준 Actor를 고를 수 있고, 비어 있으면 확인할 수 없다.
TEST(MakePrefabDialog_ActorPivotNeedsAnActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DialogBench bench(env);
    REQUIRE(bench.Show({}));
    CHECK(bench.CanConfirm());
    CHECK(!bench.dialog->ActorButton()->IsEnabled());

    REQUIRE(bench.dialog->PivotBox()->Select(static_cast<int32>(PrefabPivotKind::Actor)));
    CHECK(bench.dialog->ActorButton()->IsEnabled());
    CHECK(!bench.CanConfirm());

    REQUIRE(bench.dialog->PivotBox()->Select(static_cast<int32>(PrefabPivotKind::Center)));
    CHECK(!bench.dialog->ActorButton()->IsEnabled());
    REQUIRE(bench.dialog->AlwaysShowBox()->SetState(ui::CheckState::Unchecked));
    REQUIRE(bench.dialog->Dialog()->PressButton(OkButton));
    CHECK(bench.replies == 1);
    CHECK(bench.confirmed);
    CHECK(bench.answer.pivot == PrefabPivotKind::Center);
    CHECK(!bench.answer.alwaysShowDialog);
}

TEST(MakePrefabDialog_CancelAndRelease) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DialogBench bench(env);
    REQUIRE(bench.Show({}));
    CHECK(bench.Show({}).Error() == ErrorCode::AlreadyExists);
    REQUIRE(bench.dialog->Dialog()->PressButton(CancelButton));
    CHECK(bench.replies == 1);
    CHECK(!bench.confirmed);

    // 답하기 전에 놓으면 답이 오지 않는다.
    DialogBench released(env);
    REQUIRE(released.Show({}));
    released.dialog.Reset();
    CHECK(released.replies == 0);
}

} // namespace make_prefab_dialog_tests_file

#endif
