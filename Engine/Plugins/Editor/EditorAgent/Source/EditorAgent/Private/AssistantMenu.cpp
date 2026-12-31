#include "AssistantMenu.h"

#include "AssistantStyle.h"

#include <Core/Move.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

AssistantMenu::AssistantMenu(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : MenuAnchor(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

AssistantMenu::~AssistantMenu() noexcept = default;

void AssistantMenu::SetFill(ui::MenuFill&& fill, bool checksAtEnd) noexcept {
    fill_ = Move(fill);
    checksAtEnd_ = checksAtEnd;
    SetMenuFactory(MenuFactory::CreateRaw(this, &AssistantMenu::MakeMenu));
}

Result<SharedPtr<ui::Element>> AssistantMenu::MakeMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    ui::Application* const application = ui::Application::Find(*this);
    if (application == nullptr || !fill_.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = SharedPtr<ui::MenuContext>::TryMake(
        allocator_, allocator_, *application,
        ui::MenuLabelFactory::CreateLambda([&allocator = allocator_, shaper = shaper_](
                                               const Text& text,
                                               const ui::FontStyle& font) noexcept {
            return ui::MakeStyledLabel(allocator, shaper, text, font);
        }),
        AssistantStyle::Menu(checksAtEnd_));
    if (!context) {
        return Made::Failure(context.Error());
    }

    context.Value()->SetRoot(this);
    ui::MenuBuilder menu(context.Value(), this);
    if (auto filled = fill_.Execute(menu); !filled) {
        return Made::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(Move(panel.Value())) : Made::Failure(panel.Error());
}

} // namespace rocks::editor
