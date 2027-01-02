#include "DialogTestBench.h"

#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Controls/Button.h>

// 사용자 정의 대화상자 시험이다(Docs/Design/UiToolkit 41.3절 a3b — UE SCustomDialog).

namespace rocks::ui {

namespace {

// 내용 크기다(스크롤 최대 높이보다 작다).
constexpr Vec2 DialogContentSize{120, 40};

struct CustomDialogFixture {
    DialogBench bench;
    SharedPtr<CustomDialog> dialog;
    SharedPtr<SizeBox> content;
    int32 closedCount = 0;
    int32 closedResult = 99;
    int32 clicks[3]{};

    // 단추 셋: Save(primary·Confirm), Don't Save, Cancel(Cancel 역할).
    bool Make(bool withService = true, bool autoClose = true, bool withCancel = true,
              Delegate<bool()>&& canClose = {}) noexcept {
        if (!bench.Make(withService)) {
            return false;
        }

        Allocator& allocator = bench.owner.allocator;
        auto made = SharedPtr<CustomDialog>::TryMake(allocator, allocator, bench.owner.shaper);
        auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
        if (!made || !box || !box.Value()->SetWidthOverride(DialogContentSize.x) ||
            !box.Value()->SetHeightOverride(DialogContentSize.y)) {
            return false;
        }

        dialog = made.Value();
        content = box.Value();
        CustomDialogButton buttons[] = {
            {.text = Loc("Test.Save", "Save"),
             .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { ++clicks[0]; }),
             .role = CustomDialogButtonRole::Confirm,
             .primary = true},
            {.text = Loc("Test.DontSave", "Don't Save"),
             .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { ++clicks[1]; })},
            {.text = Loc("Test.Cancel", "Cancel"),
             .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { ++clicks[2]; }),
             .role = withCancel ? CustomDialogButtonRole::Cancel : CustomDialogButtonRole::Custom}};
        return static_cast<bool>(dialog->Initialize({.title = Loc("Test.Title", "Save Changes"),
                                                     .content = content,
                                                     .buttons = buttons,
                                                     .autoCloseOnButtonPress = autoClose,
                                                     .canClose = Move(canClose)}));
    }

    Result<void> Show() noexcept {
        return dialog->Show(*bench.opener, CustomDialog::ClosedCallback::CreateLambda(
                                               [this](int32 result) noexcept {
                                                   ++closedCount;
                                                   closedResult = result;
                                               }));
    }
};

} // namespace

// 단추를 누르면 창을 닫고 단추 콜백, 그 다음 결과(단추 번호)를 알린다. 제목·크기는 요청에 담긴다.
TEST(ToolElements_CustomDialogButtonClosesWithIndex) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    CHECK(fixture.dialog->IsOpen());
    CHECK(fixture.dialog->ModalId() == fixture.bench.service->open);
    CHECK(fixture.bench.service->title.View() == "Save Changes");
    CHECK(fixture.bench.service->size == Vec2{});
    CHECK(!fixture.bench.service->resizable);
    CHECK(fixture.dialog->ButtonCount() == 3);
    CHECK(fixture.dialog->LastPressedButton() == CustomDialogClosed);

    REQUIRE(fixture.bench.Click(*fixture.dialog->ButtonAt(1)));
    CHECK(!fixture.dialog->IsOpen());
    CHECK(fixture.bench.service->closes == 1);
    CHECK(fixture.clicks[1] == 1);
    CHECK(fixture.closedCount == 1);
    CHECK(fixture.closedResult == 1);
    CHECK(fixture.dialog->LastPressedButton() == 1);
    CHECK(fixture.dialog->ModalId() == 0);
    REQUIRE(fixture.bench.DialogFrame());
    CHECK(!fixture.bench.service->HasContent());

    // 다시 열 수 있고 마지막 단추는 비워진다.
    REQUIRE(fixture.Show());
    CHECK(fixture.dialog->LastPressedButton() == CustomDialogClosed);
    CHECK(fixture.Show().Error() == ErrorCode::AlreadyExists);
    REQUIRE(fixture.dialog->PressButton(0));
    CHECK(fixture.clicks[0] == 1 && fixture.closedResult == 0 && fixture.closedCount == 2);
}

// 창 X는 canClose가 참일 때만 닫는다. Close는 묻지 않는다.
TEST(ToolElements_CustomDialogAsksBeforeClosingByTheWindow) {
    CustomDialogFixture fixture;
    bool canClose = false;
    uint32 asked = 0;
    REQUIRE(fixture.Make(true, true, true, Delegate<bool()>::CreateLambda([&]() noexcept {
                             ++asked;
                             return canClose;
                         })));
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    fixture.bench.service->RequestClose();
    CHECK(asked == 1 && fixture.dialog->IsOpen() && fixture.closedCount == 0);
    canClose = true;
    fixture.bench.service->RequestClose();
    CHECK(asked == 2 && !fixture.dialog->IsOpen());
    CHECK(fixture.closedCount == 1 && fixture.closedResult == CustomDialogClosed);
    REQUIRE(fixture.bench.DialogFrame());

    canClose = false;
    REQUIRE(fixture.Show());
    REQUIRE(fixture.dialog->Close());
    CHECK(asked == 2 && !fixture.dialog->IsOpen() && fixture.closedCount == 2);
}

// Enter는 Confirm, Escape는 Cancel 단추다. 처음 초점은 primary 단추다.
TEST(ToolElements_CustomDialogKeysPressRoleButtons) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make());
    CHECK(fixture.dialog->InitialFocusButton() == Optional<usize>(0));
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    CHECK(fixture.bench.dialogApp.GetFocus(0).Get() == fixture.dialog->ButtonAt(0));
    REQUIRE(fixture.bench.Key(input::Key::Escape));
    CHECK(fixture.closedResult == 2 && fixture.clicks[2] == 1);

    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    // 초점을 다른 단추로 옮겨도 Escape는 Cancel이다. Enter는 초점 단추가 먼저 받는다.
    REQUIRE(fixture.bench.dialogApp.SetFocus(0, *fixture.dialog->ButtonAt(1)));
    REQUIRE(fixture.bench.Key(input::Key::Enter));
    CHECK(fixture.closedResult == 1 && fixture.clicks[1] == 1);

    // 초점 단추가 받지 않은 Enter(대화상자까지 올라온 키)는 Confirm이다.
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    const auto down = input::InputEvent::KeyDown(input::Key::Enter);
    (void)fixture.dialog->OnKeyEvent(KeyEvent{0, down});
    CHECK(fixture.closedResult == 0 && fixture.clicks[0] == 1);
}

// Cancel 역할이 없으면 Escape는 단추 없이 닫는다(-1). 창 X도 -1이다.
TEST(ToolElements_CustomDialogEscapeAndWindowCloseWithoutCancel) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make(true, true, false));
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.bench.Key(input::Key::Escape));
    CHECK(fixture.closedResult == CustomDialogClosed && fixture.closedCount == 1);
    CHECK(fixture.clicks[0] + fixture.clicks[1] + fixture.clicks[2] == 0);

    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    fixture.bench.service->RequestClose();
    CHECK(!fixture.dialog->IsOpen());
    CHECK(fixture.closedResult == CustomDialogClosed && fixture.closedCount == 2);
    CHECK(fixture.dialog->Close().Error() == ErrorCode::NotReady);
    // 닫힌 창이 빠지기 전(같은 프레임)에는 다시 열 수 없다(내용이 아직 그 창에 붙어 있다).
    CHECK(fixture.Show().Error() == ErrorCode::InvalidArgument);
    CHECK(!fixture.dialog->IsOpen());

    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.dialog->Close(7));
    CHECK(fixture.closedResult == 7 && fixture.closedCount == 3);
}

// autoClose를 끄면 단추는 콜백만 부르고 창은 열려 있다.
TEST(ToolElements_CustomDialogWithoutAutoCloseKeepsOpen) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make(true, false));
    REQUIRE(fixture.Show());
    REQUIRE(fixture.dialog->PressButton(0));
    REQUIRE(fixture.dialog->PressButton(0));
    CHECK(fixture.clicks[0] == 2);
    CHECK(fixture.dialog->IsOpen() && fixture.closedCount == 0);
    CHECK(fixture.dialog->LastPressedButton() == 0);
    REQUIRE(fixture.dialog->Close(fixture.dialog->LastPressedButton()));
    CHECK(fixture.closedResult == 0);
}

// 꺼진 단추는 눌리지 않는다(키 포함). 범위 밖은 InvalidArgument다.
TEST(ToolElements_CustomDialogDisabledButtonIgnored) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.dialog->SetButtonEnabled(2, false));
    CHECK(fixture.dialog->SetButtonEnabled(3, false).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.dialog->PressButton(3).Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    CHECK(fixture.dialog->PressButton(2).Error() == ErrorCode::NotReady);
    REQUIRE(fixture.bench.Key(input::Key::Escape));
    CHECK(fixture.dialog->IsOpen() && fixture.clicks[2] == 0);
    REQUIRE(fixture.dialog->SetButtonEnabled(2, true));
    REQUIRE(fixture.bench.Key(input::Key::Escape));
    CHECK(!fixture.dialog->IsOpen() && fixture.closedResult == 2);
}

// 처음 초점 규칙: focus 단추(마지막) > 마지막 primary·Confirm > 마지막 단추.
TEST(ToolElements_CustomDialogInitialFocusRule) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    REQUIRE(shaper);
    const auto initialFocus = [&](Span<CustomDialogButton> buttons) noexcept -> Optional<usize> {
        auto dialog = SharedPtr<CustomDialog>::TryMake(allocator, allocator, shaper);
        auto content = SharedPtr<SizeBox>::TryMake(allocator, allocator);
        if (!dialog || !content ||
            !dialog.Value()->Initialize({.content = content.Value(), .buttons = buttons})) {
            return Optional<usize>{};
        }

        return dialog.Value()->InitialFocusButton();
    };

    CustomDialogButton plain[] = {{.text = Loc("Test.A", "A")}, {.text = Loc("Test.B", "B")}};
    CHECK(initialFocus(plain) == Optional<usize>(1));
    CustomDialogButton primary[] = {
        {.text = Loc("Test.A", "A"), .primary = true},
        {.text = Loc("Test.B", "B")},
        {.text = Loc("Test.C", "C"), .role = CustomDialogButtonRole::Confirm}};
    CHECK(initialFocus(primary) == Optional<usize>(2));
    CustomDialogButton focused[] = {{.text = Loc("Test.A", "A"), .focus = true},
                                    {.text = Loc("Test.B", "B"), .primary = true},
                                    {.text = Loc("Test.C", "C")}};
    CHECK(initialFocus(focused) == Optional<usize>(0));
}

// 서비스가 없으면 NotReady, Initialize 전 Show도 NotReady, 두 번 Initialize는 AlreadyExists다.
TEST(ToolElements_CustomDialogShowFailures) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make(false));
    CHECK(fixture.Show().Error() == ErrorCode::NotReady);
    CHECK(!fixture.dialog->IsOpen());

    Allocator& allocator = fixture.bench.owner.allocator;
    auto fresh = SharedPtr<CustomDialog>::TryMake(allocator, allocator, fixture.bench.owner.shaper);
    REQUIRE(fresh);
    CHECK(fresh.Value()->Show(*fixture.bench.opener, {}).Error() == ErrorCode::NotReady);
    CHECK(fresh.Value()->Initialize({}).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.dialog->Initialize({.content = fixture.content}).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(fixture.dialog->Initialize({}).Error() == ErrorCode::AlreadyExists);
}

// 콜백 안에서 대화상자를 놓아도 결과 알림이 끝까지 가고, 창이 빠지면(다음 프레임) 풀린다.
TEST(ToolElements_CustomDialogReleasedInsideCallback) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make());
    int32 result = 99;
    REQUIRE(fixture.dialog->Show(
        *fixture.bench.opener,
        CustomDialog::ClosedCallback::CreateLambda([&fixture, &result](int32 pressed) noexcept {
            result = pressed;
            fixture.dialog = nullptr;
            fixture.content = nullptr;
        })));
    WeakPtr<CustomDialog> weak = fixture.dialog;
    CustomDialog* raw = fixture.dialog.Get();
    REQUIRE(raw->PressButton(1));
    CHECK(result == 1 && !fixture.dialog);
    CHECK(fixture.clicks[1] == 1);
    // 닫힌 창은 아직 내용을 쥔다 — 다음 프레임에 빠지면 대화상자도 풀린다.
    CHECK(weak.Lock());
    REQUIRE(fixture.bench.DialogFrame());
    CHECK(!weak.Lock());
}

// 닫힌 뒤(창이 빠지기 전) 같은 묶음의 누름·키는 무시한다(콜백이 두 번 불리지 않는다).
TEST(ToolElements_CustomDialogIgnoresInputAfterClose) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    Button& save = *fixture.dialog->ButtonAt(0);
    REQUIRE(fixture.bench.Click(save));
    CHECK(fixture.bench.Click(save));
    CHECK(fixture.clicks[0] == 1 && fixture.closedCount == 1 && fixture.closedResult == 0);
    CHECK(fixture.dialog->PressButton(0).Error() == ErrorCode::NotReady);
    const auto escape = input::InputEvent::KeyDown(input::Key::Escape);
    (void)fixture.dialog->OnKeyEvent(KeyEvent{0, escape});
    CHECK(fixture.clicks[2] == 0 && fixture.closedCount == 1);
}

// 자동 반복·수식 키가 붙은 Enter·Escape는 받지 않는다(UE FDialogCommands 조합 — 반복 없음).
TEST(ToolElements_CustomDialogIgnoresRepeatAndModifiedKeys) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    auto repeated = input::InputEvent::KeyDown(input::Key::Enter);
    repeated.repeat = true;
    (void)fixture.dialog->OnKeyEvent(KeyEvent{0, repeated});
    const auto enter = input::InputEvent::KeyDown(input::Key::Enter);
    KeyEvent shifted{0, enter};
    shifted.chord.shift = true;
    (void)fixture.dialog->OnKeyEvent(shifted);
    const auto escape = input::InputEvent::KeyDown(input::Key::Escape);
    KeyEvent controlled{0, escape};
    controlled.chord.control = true;
    (void)fixture.dialog->OnKeyEvent(controlled);
    CHECK(fixture.dialog->IsOpen() && fixture.closedCount == 0);
    (void)fixture.dialog->OnKeyEvent(KeyEvent{0, enter});
    CHECK(!fixture.dialog->IsOpen() && fixture.closedResult == 0);
}

// 요소 초점이 없어도 Enter·Escape를 받는다(20.7절 창 키 대상 — UE SCustomDialog는 SWindow
// 자신이다). 처음 초점을 받을 단추가 꺼져 있으면 초점 없이 열린다.
TEST(ToolElements_CustomDialogTakesKeysWithoutFocus) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.dialog->SetButtonEnabled(0, false));
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(!fixture.bench.dialogApp.GetFocus(0));
    // 꺼진 Confirm은 눌리지 않는다.
    REQUIRE(fixture.bench.Key(input::Key::Enter));
    CHECK(fixture.dialog->IsOpen() && fixture.clicks[0] == 0);
    REQUIRE(fixture.bench.Key(input::Key::Escape));
    CHECK(!fixture.dialog->IsOpen() && fixture.closedResult == 2);

    // 창이 OS 초점을 잃었다가 돌아오면(입력 초기화) 초점이 없다. Enter는 Confirm이다.
    REQUIRE(fixture.dialog->SetButtonEnabled(0, true));
    REQUIRE(fixture.bench.DialogFrame());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    fixture.bench.dialogApp.ResetInput();
    REQUIRE(!fixture.bench.dialogApp.GetFocus(0));
    REQUIRE(fixture.bench.Key(input::Key::Enter));
    CHECK(!fixture.dialog->IsOpen() && fixture.closedResult == 0);
}

// 호스트가 CloseModal 없이 창을 빼면(owner 창이 빠짐) 단추 없이 닫힌 것으로 알린다.
TEST(ToolElements_CustomDialogRemovedByHost) {
    CustomDialogFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.Show());
    REQUIRE(fixture.bench.DialogFrame());
    fixture.bench.service->RemoveByHost();
    CHECK(!fixture.dialog->IsOpen() && fixture.dialog->ModalId() == 0);
    CHECK(fixture.closedCount == 1 && fixture.closedResult == CustomDialogClosed);
    CHECK(fixture.bench.service->closes == 0);
    // 다시 열 수 있다.
    REQUIRE(fixture.Show());
    CHECK(fixture.dialog->IsOpen());
}

// 비운 여백·간격은 테마 키를 따르고 준 여백은 고정이다(Docs/Design/UiToolkit 42.7절 UWS3a1).
TEST(ToolElements_CustomDialogSpacingFollowsTheme) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto registry = CreateStandardStyleRegistry(bench.allocator);
    REQUIRE(bench.shaper && registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    bench.app.SetStyleRegistry(registry.Value());
    // ToolElements 앱처럼 EditorStyle을 활성 집합으로 쓴다(키는 EditorStyle 몫).
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    Allocator& allocator = bench.allocator;
    auto dialog = SharedPtr<CustomDialog>::TryMake(allocator, allocator, bench.shaper);
    auto fixed = SharedPtr<CustomDialog>::TryMake(allocator, allocator, bench.shaper);
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    auto fixedBox = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    REQUIRE(dialog && fixed && box && fixedBox);
    REQUIRE(box.Value()->SetHeightOverride(DialogContentSize.y));
    REQUIRE(fixedBox.Value()->SetHeightOverride(DialogContentSize.y));
    CustomDialogButton buttons[] = {{.text = Loc("Test.Ok", "OK")}, {.text = Loc("Test.No", "No")}};
    REQUIRE(dialog.Value()->Initialize(
        {.content = box.Value(), .buttons = buttons, .icon = icons::MenuCheck}));
    CustomDialogButton fixedButtons[] = {{.text = Loc("Test.Ok", "OK")}};
    REQUIRE(fixed.Value()->Initialize({.content = fixedBox.Value(),
                                       .buttons = fixedButtons,
                                       .rootPadding = Vec4(1, 1, 1, 1),
                                       .buttonAreaPadding = Vec4(0, 2, 0, 0),
                                       .contentAreaPadding = Vec4(3, 0, 0, 0)}));
    REQUIRE(bench.Make(dialog.Value()));
    REQUIRE(bench.host->TryAddChild(fixed.Value()));
    REQUIRE(bench.Frame());
    CHECK(dialog.Value()->GetPadding() == DefaultMetricValue(CustomDialogRootPaddingMetric));
    const float height = dialog.Value()->GetDesiredSize().y;
    const auto left = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x;
    };
    const auto gap = [&]() noexcept {
        const Element& first = *dialog.Value()->ButtonAt(0);
        return left(*dialog.Value()->ButtonAt(1)) - left(first) - first.GetGeometry().size.x;
    };
    CHECK(gap() == DefaultMetricValue(CustomDialogButtonGapMetric));
    const float fixedHeight = fixed.Value()->GetDesiredSize().y;
    // 바탕 여백 +2는 높이 +4, 단추 줄 위 +3은 높이 +3, 내용 앞 +5·아이콘 뒤 +3은 내용 왼쪽
    // +10(바탕 +2와 합)이다.
    const float boxLeft = left(*box.Value());
    const Vec4 area = DefaultMetricValue(CustomDialogButtonAreaPaddingMetric);
    REQUIRE(editor->Set<Vec4>(CustomDialogRootPaddingMetric.name, Vec4(10, 10, 10, 10)));
    REQUIRE(editor->Set<Vec4>(CustomDialogButtonAreaPaddingMetric.name,
                              Vec4(area.x, area.y + 3, area.z, area.w)));
    REQUIRE(editor->Set<Vec4>(CustomDialogContentAreaPaddingMetric.name, Vec4(5, 0, 0, 0)));
    REQUIRE(editor->Set<float>(CustomDialogButtonGapMetric.name, 11.0f));
    REQUIRE(editor->Set<float>(CustomDialogIconGapMetric.name,
                               DefaultMetricValue(CustomDialogIconGapMetric) + 3));
    REQUIRE(bench.Frame());
    CHECK(dialog.Value()->GetPadding() == Vec4(10, 10, 10, 10));
    CHECK(dialog.Value()->GetDesiredSize().y == height + 4 + 3);
    CHECK(left(*box.Value()) == boxLeft + 10);
    CHECK(gap() == 11.0f);
    // 준 여백 셋은 테마가 덮지 않는다(바탕 1 + 내용 앞 3, 높이 그대로).
    CHECK(fixed.Value()->GetPadding() == Vec4(1, 1, 1, 1));
    CHECK(left(*fixedBox.Value()) - left(*fixed.Value()) == 4);
    CHECK(fixed.Value()->GetDesiredSize().y == fixedHeight);
}

} // namespace rocks::ui
