#include "InputKeyBox.h"

#include "InputKeyCategory.h"
#include "InputKeyIcons.h"
#include "InputKeyLabels.h"
#include "InputKeyListenButton.h"
#include "InputKeyPicker.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace input_key_box_file {

namespace {

constexpr TextLiteral MultipleKeysText = Loc("InputKeyBox.MultipleValues", "Multiple Values");
constexpr TextLiteral ListenToolTip = Loc("InputKeyBox.Listen", "Select the key value.");
constexpr TextLiteral UnknownKeyToolTip =
    Loc("InputKeyBox.UnknownKey", "The engine does not know this key, so the mapping is ignored.");

constexpr float ListenGap = 2.0f;

} // namespace

} // namespace input_key_box_file

using namespace input_key_box_file;

InputKeyBox::InputKeyBox(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), storedName_(allocator) {
}

InputKeyBox::~InputKeyBox() noexcept {
    if (combo_) {
        combo_->DisconnectMenu();
    }
}

Result<void> InputKeyBox::Initialize(Args&& args) noexcept {
    if (row_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper || !(args.fontSize > 0.0f) || !args.onChosen.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    auto ready = BuildParts(*row.Value());
    if (ready) {
        ready = TryAddChild(row.Value());
    }

    if (ready) {
        row_ = Move(row.Value());
        ready = ShowKey({});
    }

    return ready;
}

Result<void> InputKeyBox::BuildParts(ui::StackPanel& row) noexcept {
    auto listen = SharedPtr<InputKeyListenButton>::TryMake(allocator_, allocator_);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    auto label =
        ui::MakePlainLabel(allocator_, args_.shaper, InputKeyDisplayName({}), args_.fontSize);
    if (!listen || !combo || !label) {
        return Result<void>::Failure(!listen  ? listen.Error()
                                     : !combo ? combo.Error()
                                              : label.Error());
    }

    auto ready = ui::EnableEllipsis(*label.Value(), allocator_, args_.shaper, args_.fontSize);
    if (ready) {
        ready = listen.Value()->Initialize(
            {.shaper = args_.shaper,
             .gamepads = args_.gamepads,
             .onHeard = Delegate<void(input::InputKey)>::CreateRaw(this, &InputKeyBox::Choose)});
    }

    if (ready) {
        ready = combo.Value()->Construct(
            {.content = label.Value(),
             .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(this, &InputKeyBox::MakeMenu),
             .focusMenuOnOpen = true});
    }

    if (ready) {
        ready = row.TryAddSlot(listen.Value(),
                               {.after = ListenGap, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = row.TryAddSlot(combo.Value(), {.rule = ui::StackSizeRule::Fill,
                                               .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        listen_ = Move(listen.Value());
        combo_ = Move(combo.Value());
        label_ = Move(label.Value());
    }

    return ready;
}

// ---- 보이기 ----

Result<void> InputKeyBox::ShowText(const Text& text) noexcept {
    auto shown = ui::BindPlainLabel(*label_, args_.shaper, text, args_.fontSize);
    // 칸이 좁으면 이름이 잘리므로 툴팁에도 보인다(UE GetKeyDescriptionToolTip).
    return shown ? ui::SetTextToolTip(*combo_, allocator_, args_.shaper, text) : Move(shown);
}

Result<void> InputKeyBox::ShowKey(StringView storedName) noexcept {
    if (!row_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (shown_ == Shown::Key && storedName_.View() == storedName) {
        return Result<void>::Success();
    }

    String copied(allocator_);
    if (auto assigned = copied.TryAssign(storedName); !assigned) {
        return assigned;
    }

    const bool unknown = IsUnknownInputKeyName(storedName);
    const auto parsed = input::ParseInputKey(storedName);
    // 빈 키의 분류에는 아이콘이 없다. 그때는 UE처럼 키보드 아이콘을 보인다.
    ui::VectorImageKey icon =
        InputKeyCategoryIcon(InputKeyCategoryOf(parsed ? parsed.Value() : input::InputKey{}));
    if (icon.IsNull()) {
        icon = InputKeyCategoryIcon(InputKeyCategory::Keyboard);
    }

    // 도중에 실패하면 다음 ShowKey가 다시 만들게 한다.
    shown_ = Shown::Nothing;
    auto ready = ShowText(StoredInputKeyDisplayName(storedName));
    if (ready) {
        ready = unknown ? listen_->ShowIcon(ui::icons::Warning, ui::ThemeSlot::Warning,
                                            Text(UnknownKeyToolTip))
                        : listen_->ShowIcon(icon, ui::ThemeSlot::Foreground, Text(ListenToolTip));
    }

    if (ready) {
        storedName_ = Move(copied);
        shown_ = Shown::Key;
    }

    return ready;
}

Result<void> InputKeyBox::ShowMultipleValues() noexcept {
    if (!row_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (shown_ == Shown::MultipleValues) {
        return Result<void>::Success();
    }

    shown_ = Shown::Nothing;
    auto ready = ShowText(Text(MultipleKeysText));
    if (ready) {
        ready = listen_->ShowIcon(InputKeyCategoryIcon(InputKeyCategory::Keyboard),
                                  ui::ThemeSlot::Foreground, Text(ListenToolTip));
    }

    if (ready) {
        shown_ = Shown::MultipleValues;
    }

    return ready;
}

// ---- 고르기 ----

Result<SharedPtr<ui::Element>> InputKeyBox::MakeMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto picker = SharedPtr<InputKeyPicker>::TryMake(allocator_, allocator_);
    if (!picker) {
        return ElementResult::Failure(picker.Error());
    }

    const ui::UiHostServices* const host = FindUiHostServices();
    const bool hosted = host != nullptr && host->TextContext().IsValid();
    auto ready = picker.Value()->Initialize(
        {.shaper = args_.shaper,
         .platform = args_.platform,
         .context = hosted ? host->TextContext() : TextContextSnapshot::Source(),
         .current = ShownKey(),
         .onPicked =
             Delegate<void(input::InputKey)>::CreateLambda([this](input::InputKey key) noexcept {
                 // 메뉴를 먼저 닫아 초점을 콤보로 돌린다(UE와 같은 차례).
                 combo_->Close();
                 Choose(key);
             })});
    return ready ? ElementResult::Success(Move(picker.Value()))
                 : ElementResult::Failure(ready.Error());
}

Optional<input::InputKey> InputKeyBox::ShownKey() const noexcept {
    if (shown_ != Shown::Key || IsUnknownInputKeyName(storedName_.View())) {
        return {};
    }

    const auto parsed = input::ParseInputKey(storedName_.View());
    return parsed ? parsed.Value() : input::InputKey{};
}

void InputKeyBox::Choose(input::InputKey key) noexcept {
    // 메뉴를 연 사이에 읽기 전용이 되었으면 쓰지 않는다(UE CanChangeKey).
    const ui::Application* const app = ui::Application::Find(*this);
    if (app == nullptr || !app->GetRoot() || !IsInputPathActive(*app->GetRoot(), false)) {
        return;
    }

    if (const Optional<input::InputKey> shown = ShownKey();
        shown.HasValue() && shown.Value() == key) {
        return;
    }

    // 받는 쪽이 이 칸을 떼도 부르는 동안은 살아 있게 한다.
    const SharedPtr<ui::Element> self = Parent() != nullptr ? Parent()->FindChild(this) : nullptr;
    args_.onChosen.ExecuteIfBound(key);
}

InputKeyListenButton* InputKeyBox::ListenButton() const noexcept {
    return listen_.Get();
}

ui::ComboButton* InputKeyBox::Combo() const noexcept {
    return combo_.Get();
}

ui::TextLabel* InputKeyBox::Label() const noexcept {
    return label_.Get();
}

InputKeyPicker* InputKeyBox::Picker() const noexcept {
    return combo_ ? ui::ElementCast<InputKeyPicker>(combo_->MenuContent()) : nullptr;
}

// ---- 배치 ----

Vec2 InputKeyBox::ComputeDesiredSize(float) const noexcept {
    return row_ ? row_->GetDesiredSize() : Vec2{};
}

Result<void> InputKeyBox::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return row_ ? row_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                : Result<void>::Success();
}

} // namespace rocks::editor
