#include "DialogTestBench.h"

#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>

// 메시지 대화상자 시험이다(Docs/Design/UiToolkit 41.3절 a3b — UE SChoiceDialog).

namespace rocks::ui {

namespace {

// 가짜 클립보드다(시험마다 비운다).
struct MessageClipboard {
    static inline String* text = nullptr;
    static inline int32 writes = 0;

    static Result<void> Write(StringView value) noexcept {
        ++writes;
        return text ? text->TryAssign(value) : Result<void>::Failure(ErrorCode::Unsupported);
    }
};

struct MessageDialogFixture {
    DialogBench bench;
    Platform platform{};
    SharedPtr<MessageDialog> dialog;
    int32 results = 0;
    AppReturnType result = AppReturnType::Ok;

    bool Make(AppMessageType type, AppMessageCategory category = AppMessageCategory::Warning,
              bool clipboard = true) noexcept {
        if (!bench.Make()) {
            return false;
        }

        if (clipboard) {
            platform.writeClipboardText = &MessageClipboard::Write;
        }

        Allocator& allocator = bench.owner.allocator;
        auto made =
            SharedPtr<MessageDialog>::TryMake(allocator, allocator, bench.owner.shaper, platform);
        if (!made) {
            return false;
        }

        dialog = made.Value();
        return static_cast<bool>(dialog->Initialize({.category = category,
                                                     .type = type,
                                                     .message = Loc("Test.Message", "Delete it?"),
                                                     .title = Loc("Test.Title", "Confirm")}));
    }

    Result<void> Show() noexcept {
        return dialog->Show(*bench.opener, MessageDialog::ResultCallback::CreateLambda(
                                               [this](AppReturnType value) noexcept {
                                                   ++results;
                                                   result = value;
                                               }));
    }

    // 열고 단추를 눌러 결과를 받는다.
    AppReturnType PressAndRead(usize index) noexcept {
        if (!Show() || !dialog->PressButton(index)) {
            return AppReturnType::NoAll;
        }

        (void)bench.DialogFrame();
        return result;
    }
};

} // namespace

// 형식별 단추 수·값·역할(첫 단추 Confirm, Cancel 단추 Cancel)이 UE SChoiceDialog 표와 같다.
TEST(ToolElements_MessageDialogButtonsPerType) {
    struct Expected {
        AppMessageType type;
        usize count;
        AppReturnType values[3];
    };

    using enum AppReturnType;
    const Expected table[] = {
        {AppMessageType::Ok, 1, {Ok}},
        {AppMessageType::YesNo, 2, {Yes, No}},
        {AppMessageType::OkCancel, 2, {Ok, Cancel}},
        {AppMessageType::YesNoCancel, 3, {Yes, No, Cancel}},
        {AppMessageType::CancelRetryContinue, 3, {Continue, Retry, Cancel}},
        {AppMessageType::YesNoYesAllNoAll, 2, {Yes, No}},
        {AppMessageType::YesNoYesAllNoAllCancel, 3, {Yes, No, Cancel}},
        {AppMessageType::YesNoYesAll, 3, {Yes, No, YesAll}},
    };
    for (const Expected& expected : table) {
        MessageDialogFixture fixture;
        REQUIRE(fixture.Make(expected.type));
        REQUIRE(fixture.dialog->ButtonCount() == expected.count);
        CHECK(fixture.dialog->InitialFocusButton() == Optional<usize>(0));
        for (usize i = 0; i < expected.count; ++i) {
            CHECK(fixture.dialog->ButtonValue(i) == expected.values[i]);
            CHECK(fixture.PressAndRead(i) == expected.values[i]);
        }

        const bool applyToAll = expected.type == AppMessageType::YesNoYesAllNoAll ||
                                expected.type == AppMessageType::YesNoYesAllNoAllCancel;
        REQUIRE(fixture.dialog->ApplyToAllCheckBox());
        CHECK((fixture.dialog->ApplyToAllCheckBox()->GetVisibility() == Visibility::Visible) ==
              applyToAll);
    }
}

// Apply to All을 켜면 Yes·No가 YesAll·NoAll이다(Cancel은 그대로).
TEST(ToolElements_MessageDialogApplyToAll) {
    MessageDialogFixture fixture;
    REQUIRE(fixture.Make(AppMessageType::YesNoYesAllNoAllCancel));
    REQUIRE(fixture.dialog->ApplyToAllCheckBox()->SetState(CheckState::Checked));
    CHECK(fixture.PressAndRead(0) == AppReturnType::YesAll);
    CHECK(fixture.PressAndRead(1) == AppReturnType::NoAll);
    CHECK(fixture.PressAndRead(2) == AppReturnType::Cancel);

    // 숨은 형식은 상태가 켜져 있어도 바꾸지 않는다.
    MessageDialogFixture hidden;
    REQUIRE(hidden.Make(AppMessageType::YesNo));
    REQUIRE(hidden.dialog->ApplyToAllCheckBox()->SetState(CheckState::Checked));
    CHECK(hidden.PressAndRead(0) == AppReturnType::Yes);
}

// Escape·창 X는 Cancel이다(Cancel 단추가 없는 형식도).
TEST(ToolElements_MessageDialogEscapeAndCloseAreCancel) {
    MessageDialogFixture fixture;
    REQUIRE(fixture.Make(AppMessageType::YesNo));
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.bench.Key(input::Key::Escape));
    CHECK(fixture.result == AppReturnType::Cancel && fixture.results == 1);

    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    fixture.bench.service->RequestClose();
    CHECK(fixture.result == AppReturnType::Cancel && fixture.results == 2);

    // Enter는 첫(Confirm) 단추다.
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.bench.Key(input::Key::Enter));
    CHECK(fixture.result == AppReturnType::Yes && fixture.results == 3);
}

// 복사 단추와 Ctrl+C가 메시지를 클립보드에 쓴다. 클립보드가 없으면 Unsupported다.
TEST(ToolElements_MessageDialogCopiesMessage) {
    MessageDialogFixture fixture;
    REQUIRE(fixture.Make(AppMessageType::Ok, AppMessageCategory::Info));
    String clipboard(fixture.bench.owner.allocator);
    MessageClipboard::text = &clipboard;
    MessageClipboard::writes = 0;
    CHECK(fixture.dialog->MessageText() == "Delete it?");
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.bench.Click(*fixture.dialog->CopyButton()));
    CHECK(clipboard.View() == "Delete it?" && MessageClipboard::writes == 1);
    CHECK(fixture.dialog->IsOpen());

    clipboard.Clear();
    REQUIRE(
        fixture.bench.dialogApp.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(fixture.bench.Key(input::Key::C));
    REQUIRE(fixture.bench.dialogApp.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    CHECK(clipboard.View() == "Delete it?" && MessageClipboard::writes == 2);
    MessageClipboard::text = nullptr;

    MessageDialogFixture none;
    REQUIRE(none.Make(AppMessageType::Ok, AppMessageCategory::Error, false));
    CHECK(none.dialog->CopyMessage().Error() == ErrorCode::Unsupported);
}

// 잘못된 인자는 InvalidArgument, Initialize 전 Show는 NotReady, 두 번째 Initialize는
// AlreadyExists다.
TEST(ToolElements_MessageDialogInitializeFailures) {
    MessageDialogFixture fixture;
    REQUIRE(fixture.Make(AppMessageType::Ok, AppMessageCategory::Success));
    CHECK(fixture.dialog->Initialize({}).Error() == ErrorCode::AlreadyExists);

    Allocator& allocator = fixture.bench.owner.allocator;
    auto fresh = SharedPtr<MessageDialog>::TryMake(allocator, allocator, fixture.bench.owner.shaper,
                                                   fixture.platform);
    REQUIRE(fresh);
    CHECK(fresh.Value()->Show(*fixture.bench.opener, {}).Error() == ErrorCode::NotReady);
    CHECK(fresh.Value()->Initialize({.type = static_cast<AppMessageType>(200)}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fresh.Value()->Initialize({.category = static_cast<AppMessageCategory>(200)}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fresh.Value()->Initialize({.wrapMessageAt = -1}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(fresh.Value()->Initialize({}));
}

} // namespace rocks::ui
