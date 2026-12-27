#include "../Private/LevelScript/LevelScriptNameDialog.h"
#include "LevelScriptTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>

// 레벨 스크립트의 이름을 묻는 대화상자의 시험이다(Docs/Design/LevelScript 4.8절): 이름 검사와
// Create 단추, 필드 이름, 패키지 고르기, 답 한 번, 취소와 놓기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_name_dialog_tests_file {

using namespace level_script_test;
using editor::LevelScriptNameDialog;
using editor::LevelScriptNameKind;

namespace {

constexpr usize CreateButton = 0;
constexpr usize CancelButton = 1;

struct DialogBench {
    DialogBench() noexcept : window(allocator), name(allocator) {
        auto made = UniquePtr<LevelScriptNameDialog>::TryMake(allocator, allocator);
        REQUIRE(made);
        dialog = Move(made.Value());
    }

    Result<void> Show(Span<const StringView> packages) noexcept {
        return dialog->Show({.from = *window.root,
                             .shaper = window.shaper,
                             .kind = kind,
                             .note = Text::FromValue("Choose a package."),
                             .name = "Maps/Stage01",
                             .packages = packages,
                             .reply = LevelScriptNameDialog::Reply::CreateLambda(
                                 [this](bool confirmed, StringView text, usize index) noexcept {
                                     ++replies;
                                     created = confirmed;
                                     package = index;
                                     CHECK(name.TryAssign(text));
                                 })});
    }

    void Type(StringView text) noexcept {
        dialog->NameBox()->Editor().SelectAllText();
        for (const char letter : text) {
            CHECK(window.dialogApp.RouteKey(
                0, input::InputEvent::Text(static_cast<uint32>(static_cast<uint8>(letter)))));
        }
    }

    bool CanCreate() noexcept {
        return dialog->Dialog()->ButtonAt(CreateButton)->IsEnabled();
    }

    SystemAllocator allocator;
    LevelScriptWindow window;
    UniquePtr<LevelScriptNameDialog> dialog;
    LevelScriptNameKind kind = LevelScriptNameKind::File;
    String name;
    uint32 replies = 0;
    usize package = 0;
    bool created = false;
};

} // namespace

TEST(LevelScriptNameDialog_ChecksTheName) {
    DialogBench bench;
    const StringView packages[] = {"Game"};
    REQUIRE(bench.Show(packages));
    CHECK(bench.dialog->PackageBox() == nullptr);
    CHECK(bench.CanCreate());

    for (const StringView bad :
         {StringView("maps/Stage01"), StringView("Stage 01"), StringView("01Stage"),
          StringView("Maps//Stage01"), StringView("Maps/"), StringView("Stage_01")}) {
        bench.Type(bad);
        CHECK(bench.dialog->NameBox()->HasError());
        CHECK(!bench.CanCreate());
    }

    bench.Type("Stage02");
    CHECK(!bench.dialog->NameBox()->HasError());
    CHECK(bench.CanCreate());
    REQUIRE(bench.dialog->Dialog()->PressButton(CreateButton));
    CHECK(bench.replies == 1);
    CHECK(bench.created);
    CHECK(bench.name.View() == "Stage02");
    CHECK(bench.package == 0);
    CHECK(bench.Show(packages).Error() == ErrorCode::AlreadyExists);
}

TEST(LevelScriptNameDialog_ChoosesThePackage) {
    DialogBench bench;
    CHECK(bench.Show({}).Error() == ErrorCode::InvalidArgument);
    const StringView packages[] = {"Ai", "Game"};
    REQUIRE(bench.Show(packages));
    REQUIRE(bench.dialog->PackageBox() != nullptr);
    CHECK(bench.dialog->PackageBox()->SelectedText() == "Ai");
    REQUIRE(bench.dialog->PackageBox()->Select(1));
    // Enter는 Create와 같다.
    CHECK(bench.window.dialogApp.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(bench.replies == 1);
    CHECK(bench.created);
    CHECK(bench.name.View() == "Maps/Stage01");
    CHECK(bench.package == 1);
}

TEST(LevelScriptNameDialog_AsksForAField) {
    DialogBench bench;
    bench.kind = LevelScriptNameKind::Field;
    // 필드는 패키지를 고르지 않는다.
    const StringView packages[] = {"Game"};
    CHECK(bench.Show(packages).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.Show({}));
    CHECK(bench.dialog->PackageBox() == nullptr);
    // 파일 이름과 달리 '/'를 쓸 수 없다.
    CHECK(!bench.CanCreate());
    for (const StringView bad : {StringView("gate"), StringView("Gate 01"), StringView("01Gate"),
                                 StringView("Maps/Gate"), StringView("Gate_01")}) {
        bench.Type(bad);
        CHECK(bench.dialog->NameBox()->HasError());
        CHECK(!bench.CanCreate());
    }

    bench.Type("Gate01");
    CHECK(bench.CanCreate());
    REQUIRE(bench.dialog->Dialog()->PressButton(CreateButton));
    CHECK(bench.created);
    CHECK(bench.name.View() == "Gate01");
}

TEST(LevelScriptNameDialog_CancelsAndCloses) {
    const StringView packages[] = {"Game"};
    DialogBench cancelled;
    REQUIRE(cancelled.Show(packages));
    REQUIRE(cancelled.dialog->Dialog()->PressButton(CancelButton));
    CHECK(cancelled.replies == 1);
    CHECK(!cancelled.created);
    CHECK(cancelled.name.IsEmpty());

    // 놓으면 답 없이 닫힌다.
    DialogBench dropped;
    REQUIRE(dropped.Show(packages));
    const SharedPtr<ui::CustomDialog> dialog = dropped.dialog->Dialog()->SharedFromThis();
    dropped.dialog.Reset();
    CHECK(dropped.replies == 0);
    CHECK(!dialog->IsOpen());
}

} // namespace level_script_name_dialog_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
