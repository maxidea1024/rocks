#include "AssistantFindBar.h"

#include "AssistantStyle.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/HorizontalStack.h>

namespace rocks::editor {

namespace {

constexpr Vec4 BarPadding{6, 5, 5, 5};
constexpr float BarGap = 4.0f;
constexpr float CloseIcon = 14.0f;
constexpr float CloseSize = 22.0f;

} // namespace

AssistantFindBar::AssistantFindBar(Allocator& allocator, AssistantParts& parts,
                                   Args&& args) noexcept
    : Frame(allocator), parts_(parts), args_(Move(args)) {
}

AssistantFindBar::~AssistantFindBar() noexcept {
    // 글 칸의 늦춘 알림이 이 요소를 부르지 않게 한다.
    if (search_) {
        search_->ResetCallbacks();
    }
}

Result<void> AssistantFindBar::Build() noexcept {
    search_ = parts_.Make<ui::SearchBox>(parts_.Shaper(), parts_.GetPlatform());
    if (search_) {
        parts_.Check(search_->Initialize(
            {.hint = Loc("EditorAgent.Find.Hint", "Find in chat"),
             .fontSize = AssistantStyle::BodySize,
             .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                 [this](StringView text) noexcept { args_.onText.ExecuteIfBound(text); }),
             .onSearch = Delegate<void(bool)>::CreateLambda(
                 [this](bool next) noexcept { args_.onStep.ExecuteIfBound(next); })}));
    }

    auto row = parts_.Row(BarGap);
    ui::StackSlot fill = ui::Fill(1);
    fill.alignment = ui::StackAlignment::Center;
    parts_.Add(row, search_, fill);
    parts_.Add(
        row,
        parts_.IconButton(
            ui::icons::CloseSmall, CloseIcon, CloseSize, Loc("EditorAgent.Find.Close", "Close"),
            Delegate<void()>::CreateLambda([this]() noexcept { args_.onClose.ExecuteIfBound(); })),
        {.alignment = ui::StackAlignment::Center});
    if (parts_.IsGood()) {
        parts_.Check(SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Panel, AssistantStyle::ChipRadius,
                                       ui::ThemeSlot::DropdownOutline, AssistantStyle::Outline)));
        parts_.Check(SetPadding(BarPadding));
        parts_.Check(TryAddChild(row));
    }

    return parts_.Take();
}

void AssistantFindBar::Focus(uint32 user) noexcept {
    if (ui::Application* const application = ui::Application::Find(*this)) {
        // 초점을 주지 못해도 칸은 보이므로 누르면 된다.
        static_cast<void>(application->SetFocus(user, search_->Box()->Editor()));
        search_->Box()->Editor().SelectAllText();
    }
}

void AssistantFindBar::ShowResult(Optional<ui::SearchResultInfo> result) noexcept {
    search_->SetSearchResult(result);
}

bool AssistantFindBar::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                         ui::KeyChord chord) noexcept {
    using input::Key;
    if (event.type == input::InputEventType::KeyDown && !chord.control && !chord.alt &&
        !chord.super && !search_->Box()->Editor().IsComposing()) {
        if (event.key == Key::Escape) {
            args_.onClose.ExecuteIfBound();
            return true;
        }

        if ((event.key == Key::Enter || event.key == Key::NumpadEnter) &&
            search_->Box()->Editor().IsFocused()) {
            // 아직 알리지 않은 글이 있으면 먼저 찾는다.
            args_.onText.ExecuteIfBound(search_->GetText());
            args_.onStep.ExecuteIfBound(!chord.shift);
            return true;
        }
    }

    return Frame::OnPreviewKeyChord(user, event, chord);
}

} // namespace rocks::editor
