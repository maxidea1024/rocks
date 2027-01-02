#include "ConsoleExecutorCombo.h"

#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

namespace console_executor_combo_file {

constexpr Vec2 IconSize{16.0f, 16.0f};

constexpr TextLiteral ExecutorText =
    Loc("Shell.Console.Executor", "Cmd",
        {.note = "Status bar console: the only command interpreter. Keep it very short."});
constexpr TextLiteral ExecutorToolTipText =
    Loc("Shell.Console.ExecutorToolTip", "Runs console commands and changes console settings");

// 메뉴를 만들 재료다. 콤보의 메뉴 함수가 쥔다.
struct ExecutorMenu {
    Allocator* allocator = nullptr;
    SharedPtr<ui::TextShaper> shaper;
    // 콤보가 이 재료를 쥐므로 되가리키기만 한다.
    ui::ComboButton* combo = nullptr;
    Delegate<void()> onPicked;
};

Result<SharedPtr<ui::Element>> MakeMenu(ExecutorMenu& source) noexcept {
    auto context =
        ui::MenuContext::ForElement(*source.allocator, *source.combo, source.shaper, *source.combo);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    // 실행기는 하나다(UE의 다른 실행기인 Python과 Verse는 없다).
    ExecutorMenu* const self = &source;
    ui::MenuBuilder menu(context.Value(), source.combo);
    menu.BeginSection();
    menu.AddEntry(ExecutorText,
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->onPicked.ExecuteIfBound(); }),
                   .isChecked = Delegate<bool()>::CreateLambda([]() noexcept { return true; }),
                   .check = ui::MenuCheckKind::Radio,
                   .icon = ui::icons::Console,
                   .toolTip = ExecutorToolTipText});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

} // namespace console_executor_combo_file

} // namespace

using namespace console_executor_combo_file;

Result<SharedPtr<ui::ComboButton>> MakeConsoleExecutorCombo(Allocator& allocator,
                                                            const SharedPtr<ui::TextShaper>& shaper,
                                                            float spacing,
                                                            Delegate<void()>&& onPicked) noexcept {
    using ComboResult = Result<SharedPtr<ui::ComboButton>>;
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto label = ui::MakeStyledLabel(allocator, shaper, ExecutorText, ui::FontStyle{});
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    auto menu = SharedPtr<ExecutorMenu>::TryMake(allocator);
    if (!image || !label || !row || !combo || !menu) {
        return ComboResult::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    ExecutorMenu& source = *menu.Value();
    source.allocator = &allocator;
    source.shaper = shaper;
    source.combo = combo.Value().Get();
    source.onPicked = Move(onPicked);

    image.Value()->SetDesiredSize(IconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Console, IconSize, ui::ThemeSlot::Foreground));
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
        built = combo.Value()->Construct(
            {.content = row.Value(),
             .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                 [held = menu.Value()]() noexcept { return MakeMenu(*held); })});
    }

    if (built) {
        built = combo.Value()->SetThemeComboStyle(ui::SimpleComboBoxStyleName,
                                                  ui::DefaultSimpleComboBoxStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*combo.Value(), allocator, shaper, ExecutorToolTipText);
    }

    return built ? ComboResult::Success(combo.Value()) : ComboResult::Failure(built.Error());
}

} // namespace rocks::editor
