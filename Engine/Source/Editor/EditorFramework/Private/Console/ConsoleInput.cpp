#include "ConsoleInput.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <ConsoleUi/ConsoleSession.h>
#include <ConsoleUi/OutputLog.h>
#include <Core/Diagnostics/Log.h>
#include <Base/NumericLimits.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

namespace {

// 입력 상자 폭이다(UE SConsoleInputBox — SOutputLog.cpp 255행 Min 300·Max 600).
constexpr float ConsoleInputMinWidth = 300.0f;
constexpr float ConsoleInputMaxWidth = 600.0f;
constexpr Vec2 ConsoleIconSize{16.0f, 16.0f};
constexpr uint32 ConsoleUser = 0;

constexpr TextLiteral ConsoleExecutorText =
    Loc("Shell.Console.Executor", "Cmd",
        {.note = "Status bar console: the only command interpreter. Keep it very short."});
constexpr TextLiteral ConsoleExecutorToolTipText =
    Loc("Shell.Console.ExecutorToolTip", "Runs console commands and changes console settings");

} // namespace

ConsoleInput::ConsoleInput(Allocator& allocator) noexcept
    : ui::Frame(allocator), allocator_(allocator) {
}

Result<void> ConsoleInput::Initialize(InitArgs&& args) noexcept {
    if (input_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.console == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    console_ = args.console;
    shaper_ = Move(args.shaper);
    isConsoleKey_ = Move(args.isConsoleKey);
    onConsoleKey_ = Move(args.onConsoleKey);

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto width = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!row || !width) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // Frame 기본 붓은 흰 바탕이다. 상태 표시줄 바탕이 비치게 비운다.
    Result<void> built = SetStyleBrush(ui::StyleBrush::None());
    if (built) {
        built = BuildCombo(args.spacing);
    }

    if (built) {
        built = BuildInput();
    }

    if (built) {
        built = width.Value()->SetSizeRange({ConsoleInputMinWidth, 0.0f},
                                            {ConsoleInputMaxWidth, NumericLimits<float>::Max()});
    }

    if (built) {
        built = width.Value()->TryAddChild(input_);
    }

    if (built) {
        built =
            row.Value()->TryAddSlot(combo_, ui::StackSlot{.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            width.Value(),
            ui::StackSlot{.before = args.spacing, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = TryAddChild(row.Value());
    }

    return built;
}

Result<void> ConsoleInput::BuildCombo(float spacing) noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = ui::MakeStyledLabel(allocator_, shaper_, ConsoleExecutorText, ui::FontStyle{});
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!image || !label || !row || !combo) {
        return Result<void>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize(ConsoleIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Console, ConsoleIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = row.Value()->TryAddSlot(image.Value(),
                                        ui::StackSlot{.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            label.Value(),
            ui::StackSlot{.before = spacing, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = combo.Value()->Construct({.content = row.Value(),
                                          .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                              this, &ConsoleInput::MakeExecutorMenu)});
    }

    if (built) {
        built = combo.Value()->SetThemeComboStyle(ui::SimpleComboBoxStyleName,
                                                  ui::DefaultSimpleComboBoxStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*combo.Value(), allocator_, shaper_, ConsoleExecutorToolTipText);
    }

    if (built) {
        combo_ = Move(combo.Value());
    }

    return built;
}

Result<SharedPtr<ui::Element>> ConsoleInput::MakeExecutorMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *combo_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    // 실행기는 하나다(UE의 다른 실행기 — Python·Verse — 는 없다). 고르면 입력 상자로 간다.
    ui::MenuBuilder menu(context.Value(), combo_.Get());
    menu.BeginSection();
    menu.AddEntry(ConsoleExecutorText,
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       if (auto focused = FocusInput(false); !focused) {
                           Log::Warning(LogEditorFramework,
                                        "The console input could not take keyboard focus ({Error})",
                                        ErrorCodeName(focused.Error()));
                       }
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda([]() noexcept { return true; }),
                   .check = ui::MenuCheckKind::Radio,
                   .icon = ui::icons::Console,
                   .toolTip = ConsoleExecutorToolTipText});
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

Result<void> ConsoleInput::BuildInput() noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto input =
        SharedPtr<ui::SuggestionTextBox>::TryMake(allocator_, allocator_, shaper_, clipboard);
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    Result<void> built = input.Value()->Initialize(
        {.listPlacement = ui::MenuPlacement::Above,
         .onKeyPreview =
             Delegate<bool(const ui::KeyEvent&)>::CreateRaw(this, &ConsoleInput::PreviewKey),
         .onShowingSuggestions = ui::SuggestionTextBox::SuggestionFactory::CreateRaw(
             console_, &ui::ConsoleSession::Suggest),
         .onShowingHistory = ui::SuggestionTextBox::HistoryFactory::CreateRaw(
             console_, &ui::ConsoleSession::ListHistory),
         .onTextCommitted = ui::SuggestionTextBox::CommitHandler::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 if (reason == ui::TextCommitReason::Enter) {
                     Submit(text);
                 }
             })});
    if (built) {
        built = input.Value()->Box()->Editor().SetHintText(ui::OutputLogCommandHint);
    }

    if (built) {
        input_ = Move(input.Value());
    }

    return built;
}

void ConsoleInput::ClearInput() noexcept {
    if (auto cleared = input_->SetText(""); !cleared) {
        Log::Warning(LogEditorFramework, "The console input could not be cleared ({Error})",
                     ErrorCodeName(cleared.Error()));
    }
}

void ConsoleInput::Submit(StringView text) noexcept {
    if (text.TrimAscii().IsEmpty()) {
        return;
    }

    // text는 상자 버퍼일 수 있다 — 비우기 전에 복사한다.
    String line(allocator_);
    if (auto copied = line.TryAssign(text); !copied) {
        Log::Warning(LogEditorFramework, "The console line could not be copied ({Error})",
                     ErrorCodeName(copied.Error()));
        return;
    }

    ClearInput();
    console_->Execute(line.View());
}

bool ConsoleInput::PreviewKey(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::Text) {
        const bool swallow = swallowText_;
        swallowText_ = false;
        return swallow;
    }

    swallowText_ = false;
    if (key.input.type != input::InputEventType::KeyDown) {
        return false;
    }

    if (isConsoleKey_.IsBound() && isConsoleKey_.Execute(key.chord)) {
        // 누르고 있는 반복은 순환을 더 돌리지 않는다.
        swallowText_ = true;
        if (!key.input.repeat) {
            onConsoleKey_.ExecuteIfBound();
        }

        return true;
    }

    if (key.input.key != input::Key::Escape || input_->IsShowingSuggestions()) {
        return false;
    }

    if (input_->GetText().IsEmpty()) {
        RestoreFocus();
    } else {
        ClearInput();
    }

    return true;
}

bool ConsoleInput::HasInputFocus() const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> focus =
        app != nullptr ? app->GetFocus(ConsoleUser) : SharedPtr<ui::Element>();
    return focus && input_ && focus->IsWithin(*input_);
}

void ConsoleInput::RememberFocus(const ui::Application& app) noexcept {
    const SharedPtr<ui::Element> focus = app.GetFocus(ConsoleUser);
    if (!focus || !focus->IsWithin(*this)) {
        previousFocus_ = WeakPtr<ui::Element>(focus);
    }
}

ui::PointerReply ConsoleInput::OnPreviewPointerDown(const ui::PointerEvent& event) noexcept {
    if (const ui::Application* app = ui::Application::Find(*this)) {
        RememberFocus(*app);
    }

    return ui::Frame::OnPreviewPointerDown(event);
}

Result<void> ConsoleInput::FocusInput(bool fromKey) noexcept {
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr || !input_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    RememberFocus(*app);
    auto focused = app->SetFocus(ConsoleUser, input_->Box()->Editor());
    swallowText_ = fromKey && focused;
    return focused;
}

void ConsoleInput::RestoreFocus() noexcept {
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        return;
    }

    const SharedPtr<ui::Element> previous = previousFocus_.Lock();
    previousFocus_.Reset();
    if (previous && ui::Application::Find(*previous) == app &&
        app->SetFocus(ConsoleUser, previous)) {
        return;
    }

    // 돌아갈 요소가 없다(닫혔거나 창 초점이었다) — 초점을 비워 창이 키를 받게 한다.
    if (auto cleared = app->SetFocus(ConsoleUser, SharedPtr<ui::Element>()); !cleared) {
        Log::Warning(LogEditorFramework, "The console input could not give up focus ({Error})",
                     ErrorCodeName(cleared.Error()));
    }
}

} // namespace rocks::editor
